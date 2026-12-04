"""Private-fixture engine ROM patch/export/reopen protocol and failure controls."""
import hashlib
import json
import os
from pathlib import Path
import struct
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
ENGINE = Path(os.environ.get('GTB_TEST_ENGINE', ROOT / 'build/win-x64/bin/gtb-engine.exe'))
ROM = Path(os.environ.get('GTB_TEST_ROM', ROOT.parents[1] / 'ROMs/Goof Troop (U) [!].smc'))
BANK = Path(os.environ.get('GTB_SOUNDBANK', ROOT.parents[1] / 'Music Sources/SPC/08 Hamlet.spc'))
EARLY = dict(mode='early-capcom-v1', sourceProfile='final-fight', headerVolume=88, channelMode='stereo')
SECOND = dict(EARLY, sourceProfile='un-squadron', headerVolume=120, channelMode='mono')
STOCK = dict(mode='stock')
ASM = '''.base $0D20
dw melody,stop,stop,stop,stop,stop,stop,stop
stop: db $17
melody: db $08,$00,$09,$04,$05,$02,$00,$06,$FF,$07,$7F,$19,$7F,$18,$C0
repeat: db $81,$83,$85,$83,$16
dw repeat
'''


def run(*requests):
    result = subprocess.run([str(ENGINE)], input=''.join(json.dumps(r) + '\n' for r in requests),
                            env=dict(os.environ, GTB_SOUNDBANK=str(BANK)), cwd=ROOT,
                            capture_output=True, text=True, timeout=90)
    if result.returncode:
        raise AssertionError('engine process failed')
    replies = [json.loads(line) for line in result.stdout.splitlines()]
    if len(replies) != len(requests):
        raise AssertionError('protocol reply count differs')
    return replies


def pc_for(image, slot):
    offset = 512 if len(image) % 0x8000 == 512 else 0
    low, bank = struct.unpack_from('<HB', image, offset + 0x20000 + slot * 3)
    return offset + ((bank | 0x84) & 127) * 0x8000 + (low & 32767)


class CompatibilityRom(unittest.TestCase):
    def test_owned_stock_edit_overflow_rolls_back_and_session_keeps_reservation(self):
        # Fill the reserved window with reachable notes, not inert tail padding
        # that an IR serializer could discard before validating the edit.
        settings = '$08,$00,$09,$04,$05,$02,$00,$06,$FF,$07,$7F,$19,$7F,$18,$C0'
        notes = ','.join(['$81'] * (0x2be0 - 17 - 15 - 1))
        asm = '.base $0D20\ndw melody,stop,stop,stop,stop,stop,stop,stop\nstop: db $17\n'
        asm += 'melody: db ' + settings + '\ndb ' + notes + ',$17\n'
        with tempfile.TemporaryDirectory(dir=ROOT / 'build', prefix='compatibility-rom-budget-') as directory:
            image, session = Path(directory) / 'budget.sfc', Path(directory) / 'budget.gtb'
            replies = run(dict(cmd='importAsm', asm=asm), dict(cmd='setCompatibility', compatibility=EARLY),
                          dict(cmd='exportRom', rom=str(ROM), slot=16, path=str(image)),
                          dict(cmd='setCompatibility', compatibility=STOCK), dict(cmd='state'),
                          dict(cmd='addSetting', track=0, tick=0, type='lfo', value=0, value2=1),
                          dict(cmd='state'), dict(cmd='saveSession', path=str(session)),
                          dict(cmd='openSession', path=str(session)), dict(cmd='state'))
            for index in (0, 1, 2, 3, 4, 6, 7, 8, 9):
                self.assertTrue(replies[index]['ok'], f'budget request {index} failed')
            self.assertEqual(replies[4]['state']['budget']['used'], 0x2be0)
            self.assertFalse(replies[5]['ok'])
            self.assertIn('exceeds the ARAM song window', replies[5]['error'])
            self.assertTrue(replies[4]['state'] == replies[6]['state'], 'failed edit changed song or history')
            self.assertEqual(replies[9]['state']['compatibility'], STOCK)
            self.assertTrue(replies[9]['state']['compatibilityReservation'])
            self.assertEqual(replies[9]['state']['budget']['total'], 0x2be0)

    def test_export_reopen_reuse_stock_restore_and_session_budget(self):
        original = hashlib.sha256(ROM.read_bytes()).digest()
        with tempfile.TemporaryDirectory(dir=ROOT / 'build', prefix='compatibility-rom-') as directory:
            root = Path(directory)
            first, again, restored, second, session = [root / name for name in
                ('first.sfc', 'again.sfc', 'restored.sfc', 'second.sfc', 'song.gtb')]
            requests = [
                dict(cmd='importAsm', asm=ASM), dict(cmd='setCompatibility', compatibility=EARLY),
                dict(cmd='exportRom', rom=str(ROM), slot=16, path=str(first)),
                dict(cmd='listRomSongs', path=str(first)), dict(cmd='close'),
                dict(cmd='openRom', path=str(first), slot=16),
                dict(cmd='exportRom', path=str(again)),
                dict(cmd='setCompatibility', compatibility=STOCK),
                dict(cmd='saveSession', path=str(session)), dict(cmd='openSession', path=str(session)),
                dict(cmd='exportRom', rom=str(first), slot=16, path=str(restored)),
                dict(cmd='openRom', path=str(restored), slot=16),
                dict(cmd='openRom', path=str(first), slot=17),
                dict(cmd='setCompatibility', compatibility=SECOND),
                dict(cmd='exportRom', path=str(second)), dict(cmd='listRomSongs', path=str(second)),
                dict(cmd='openRom', path=str(second), slot=17),
            ]
            replies = run(*requests)
            for index, reply in enumerate(replies):
                self.assertTrue(reply['ok'], f'request {index} failed: {reply.get("error")}')
            self.assertTrue(replies[2]['relocated'])
            self.assertFalse(replies[6]['relocated'])
            self.assertEqual(first.read_bytes(), again.read_bytes())
            self.assertEqual(len(first.read_bytes()), 0x100000)
            self.assertEqual(len(second.read_bytes()), 0x100000)
            self.assertEqual(replies[5]['state']['compatibility'], EARLY)
            self.assertEqual(replies[16]['state']['compatibility'], SECOND)
            for index in (2, 5, 6, 7, 9, 10, 11):
                self.assertTrue(replies[index]['state']['compatibilityReservation'])
                self.assertEqual(replies[index]['state']['budget']['total'], 0x2be0)
            self.assertEqual(replies[11]['state']['compatibility'], STOCK)
            slots = {slot['slot']: slot for slot in replies[15]['slots']}
            self.assertEqual(len(slots), 19)
            self.assertEqual(slots[16]['compatibility'], EARLY)
            self.assertEqual(slots[17]['compatibility'], SECOND)
            self.assertEqual(slots[18]['compatibility'], STOCK)
            doc = json.loads(session.read_text())
            self.assertTrue(doc['compatibilityReservation'])
            self.assertEqual(doc['allocation'], 0x2be0)
            self.assertEqual(doc['compatibility'], STOCK)
            self.assertEqual(hashlib.sha256(ROM.read_bytes()).digest(), original)

    def test_corruption_and_metadata_errors_preserve_state_and_destinations(self):
        with tempfile.TemporaryDirectory(dir=ROOT / 'build', prefix='compatibility-rom-reject-') as directory:
            root = Path(directory)
            image, broken, destination, session = [root / name for name in
                ('source.sfc', 'broken.sfc', 'existing.sfc', 'source.gtb')]
            replies = run(dict(cmd='importAsm', asm=ASM), dict(cmd='setCompatibility', compatibility=EARLY),
                          dict(cmd='exportRom', rom=str(ROM), slot=16, path=str(image)),
                          dict(cmd='setCompatibility', compatibility=STOCK),
                          dict(cmd='saveSession', path=str(session)))
            self.assertTrue(all(reply['ok'] for reply in replies))
            variants = []
            bad = bytearray(image.read_bytes())
            bad[pc_for(bad, 16) + 0x3000 + 14] ^= 1
            variants.append(bad)
            bad = bytearray(image.read_bytes())
            struct.pack_into('<H', bad, pc_for(bad, 0), 65535)
            variants.append(bad)
            for data in variants:
                broken.write_bytes(data)
                destination.write_bytes(b'unchanged')
                replies = run(dict(cmd='openRom', path=str(image), slot=16), dict(cmd='state'),
                              dict(cmd='openRom', path=str(broken), slot=16), dict(cmd='state'),
                              dict(cmd='listRomSongs', path=str(broken)),
                              dict(cmd='exportRom', rom=str(broken), slot=16, path=str(destination)),
                              dict(cmd='state'))
                self.assertFalse(replies[2]['ok'])
                self.assertFalse(replies[4]['ok'])
                self.assertFalse(replies[5]['ok'])
                self.assertEqual(replies[1]['state'], replies[3]['state'])
                self.assertEqual(replies[1]['state'], replies[6]['state'])
                self.assertEqual(destination.read_bytes(), b'unchanged')
            document = json.loads(session.read_text())
            for key, value in [('compatibilityReservation', 'invalid'), ('allocation', 'invalid'),
                               ('allocation', -1), ('allocation', 65536)]:
                malformed = root / 'malformed.gtb'
                malformed.write_text(json.dumps(dict(document, **{key: value})))
                replies = run(dict(cmd='openRom', path=str(image), slot=16), dict(cmd='state'),
                              dict(cmd='openSession', path=str(malformed)), dict(cmd='state'))
                self.assertFalse(replies[2]['ok'])
                self.assertEqual(replies[1]['state'], replies[3]['state'])


if __name__ == '__main__':
    unittest.main()
