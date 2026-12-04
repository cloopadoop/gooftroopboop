"""Actual CLI/engine MIDI timing tests with synthetic music and an external bank.

Set GTB_SOUNDBANK, GTB_CLI and optionally GTB_TEST_ENGINE. --work must be an
existing ignored test-output directory. No commercial inputs are bundled.
"""
import argparse
import csv
import hashlib
import json
import os
from pathlib import Path
import subprocess
import unittest
import mido

ROOT = Path(__file__).resolve().parents[1]
HIDDEN = getattr(subprocess, 'CREATE_NO_WINDOW', 0)
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('--work', type=Path, required=True)
parser.add_argument('--reference-exe', type=Path)
args, extra = parser.parse_known_args()
WORK = args.work.resolve()
if not WORK.is_dir():
    raise SystemExit('An existing owned test output directory is required')
BANK = Path(os.environ['GTB_SOUNDBANK']).resolve()
CLI = Path(os.environ['GTB_CLI']).resolve()
ENGINE = Path(os.environ.get('GTB_TEST_ENGINE', str(ROOT/'build/win-x64/bin/gtb-engine.exe'))).resolve()

def engine(requests):
    result = subprocess.run([str(ENGINE)], input=''.join(json.dumps(r)+'\n' for r in requests),
        text=True, capture_output=True, timeout=30, creationflags=HIDDEN)
    rows = [json.loads(line) for line in result.stdout.splitlines()]
    if result.returncode or len(rows) != len(requests) or not all(row.get('ok') for row in rows):
        raise AssertionError('Engine operation failed')
    return rows

def midi_fixture(path, notes, tempos=((0, 500000),), controls=(), programs=()):
    song = mido.MidiFile(type=1, ticks_per_beat=48)
    track = mido.MidiTrack();song.tracks.append(track)
    events = [(0, 0, mido.Message('program_change', channel=0, program=7))]
    events += [(tick, 1, mido.MetaMessage('set_tempo', tempo=value)) for tick, value in tempos]
    events += [(tick, 2, mido.Message('control_change', channel=0, control=cc, value=value))
               for tick, cc, value in controls]
    events += [(tick, 2, mido.Message('program_change', channel=0, program=value)) for tick, value in programs]
    for start, duration, key in notes:
        events += [(start, 3, mido.Message('note_on', channel=0, note=key, velocity=90)),
                   (start+duration, 0, mido.Message('note_off', channel=0, note=key, velocity=0))]
    previous = 0
    for tick, _, event in sorted(events, key=lambda item: (item[0], item[1])):
        track.append(event.copy(time=tick-previous));previous=tick
    song.save(path)

class MidiTiming(unittest.TestCase):
    def convert(self, name, notes, tempos=((0, 500000),), controls=(), duration=0, programs=()):
        source, spc, binary = [WORK/(name+suffix) for suffix in ('.mid', '.spc', '.bin')]
        midi_fixture(source, notes, tempos, controls, programs)
        result = subprocess.run([str(CLI), 'midi2spc', str(source), str(spc), '--template', str(BANK),
            '--out-bin', str(binary), '--no-default-map', '--no-strip-automation',
            '--duration', str(duration)], capture_output=True, text=True, timeout=30, creationflags=HIDDEN)
        self.assertEqual(result.returncode, 0, result.stderr[-600:])
        self.converter_output = result.stdout + result.stderr
        return engine([{'cmd': 'open', 'path': str(spc)}])[0]['state']

    def sounding(self, state):
        return sorted((n['tick'], n['len'], n['pitch']) for t in state['tracks']
                      for n in t['notes'] if not n['rest'] and not n['loopRepeat'])

    def test_every_short_and_long_duration_is_one_note(self):
        lengths = list(range(2, 42)) + [95, 97, 191, 193, 255, 257, 385]
        notes = []
        tick = 0
        for i, length in enumerate(lengths):
            notes.append((tick, length, 60+i%5));tick += length+12
        state = self.convert('durations', notes)
        self.assertEqual(self.sounding(state), notes)

    def test_tempo_changes_inside_sustained_note_keep_their_ticks(self):
        notes = [(0, 96, 60), (108, 24, 64)]
        tempos = [(0, 500000), (12, 400000), (38, 600000), (66, 450000)]
        state = self.convert('tempo-boundaries', notes, tempos)
        self.assertEqual(self.sounding(state), notes)
        self.assertEqual([x['tick'] for x in state['tempoMap']], [0, 12, 38, 66])

    def test_volume_changes_inside_note_do_not_retrigger_or_move(self):
        state = self.convert('volume-boundaries', [(0, 96, 60)], controls=[(12, 7, 60), (38, 7, 90)])
        self.assertEqual(self.sounding(state), [(0, 96, 60)])
        volumes = [(s['tick'], s['value']) for t in state['tracks'] for s in t['settings'] if s['type']=='volume']
        self.assertIn((12, 120), volumes)
        self.assertIn((38, 180), volumes)

    def test_program_change_keeps_held_note_on_its_original_instrument(self):
        state = self.convert('held-program', [(0, 96, 60), (108, 24, 64)], programs=[(12, 8)])
        actual = sorted((n['tick'], n['len'], n['pitch'], n['program']) for t in state['tracks']
                        for n in t['notes'] if not n['rest'])
        self.assertEqual(actual, [(0, 96, 60, 7), (108, 24, 64, 8)])

    def test_unrepresentable_boundaries_do_not_accumulate_drift(self):
        notes = [(i*8+1, 7, 60+i%3) for i in range(32)]
        actual = self.sounding(self.convert('one-tick-boundaries', notes))
        self.assertEqual(len(actual), len(notes))
        for (start, length, pitch), (wanted, duration, key) in zip(actual, notes):
            self.assertLessEqual(abs(start-wanted), 1)
            self.assertLessEqual(abs(start+length-wanted-duration), 1)
            self.assertEqual(pitch, key)

    def test_default_midi_tempo_does_not_inherit_bank_tempo(self):
        state = self.convert('implicit-tempo', [(0, 96, 60)], tempos=[])
        self.assertLess(abs(state['tempoBpm']-120), .2)

    def test_future_tempo_does_not_replace_initial_midi_default(self):
        state = self.convert('future-tempo', [(0, 96, 60)], tempos=[(48, 333333)])
        self.assertEqual([x['tick'] for x in state['tempoMap']], [0, 48])
        self.assertLess(abs(state['tempoMap'][0]['bpm']-120), .2)
        self.assertLess(abs(state['tempoMap'][1]['bpm']-180), .2)

    def test_collapsed_short_note_is_reported_without_moving_later_note(self):
        state = self.convert('collapsed-note', [(0, 1, 60), (8, 3, 62)])
        self.assertEqual(self.sounding(state), [(8, 3, 62)])
        self.assertIn('collapsed', self.converter_output)

    def test_session_reopen_keeps_converted_timeline(self):
        expected = [(0, 19, 60), (24, 31, 64), (60, 193, 67)]
        state = self.convert('session', expected)
        path = WORK/'session.gtb'
        replies = engine([{'cmd': 'open', 'path': str(WORK/'session.spc')},
                          {'cmd': 'saveSession', 'path': str(path)}, {'cmd': 'openSession', 'path': str(path)}])
        self.assertEqual(self.sounding(replies[-1]['state']), self.sounding(state))

    def test_plain_midi_export_carries_the_entire_native_tempo_map(self):
        state = self.convert('export-tempos', [(0, 96, 60), (108, 24, 64)],
            tempos=[(0, 500000), (12, 400000), (38, 600000), (66, 450000)])
        target = WORK/'export-tempos-result.mid'
        engine([{'cmd': 'open', 'path': str(WORK/'export-tempos.spc')},
                {'cmd': 'exportMidi', 'path': str(target)}])
        absolute = 0;actual = []
        for event in mido.merge_tracks(mido.MidiFile(target).tracks):
            absolute += event.time
            if event.type == 'set_tempo':
                actual.append((absolute, event.tempo))
        expected = [(x['tick'], round(60000000/x['bpm'])) for x in state['tempoMap']]
        self.assertEqual(actual, expected)

    def test_over_budget_rejects_without_overwriting_either_output(self):
        source, spc, binary = [WORK/('too-large'+suffix) for suffix in ('.mid', '.spc', '.bin')]
        midi_fixture(source, [(i*12, 7, 60+i%12) for i in range(5000)])
        spc.write_bytes(b'preserve-spc');binary.write_bytes(b'preserve-bin')
        result = subprocess.run([str(CLI), 'midi2spc', str(source), str(spc), '--template', str(BANK),
            '--out-bin', str(binary), '--no-default-map', '--duration', '0'], capture_output=True,
            text=True, timeout=30, creationflags=HIDDEN)
        self.assertNotEqual(result.returncode, 0)
        self.assertEqual(spc.read_bytes(), b'preserve-spc')
        self.assertEqual(binary.read_bytes(), b'preserve-bin')

    def test_non_full_gate_is_owned_by_the_whole_note(self):
        state = self.convert('gate', [(0, 192, 60)], controls=[(64, 7, 90)], duration=180)
        notes = [n for t in state['tracks'] for n in t['notes'] if not n['rest']]
        self.assertEqual(len(notes), 1)
        self.assertLessEqual(abs(notes[0]['dur']-135), 1)

class MidiDriver(MidiTiming):
    def test_driver_does_not_retrigger_sustain_fragments(self):
        self.assertIsNotNone(args.reference_exe)
        reference = args.reference_exe.resolve()
        for name, notes, controls in [
                ('attack-long', [(0, 193, 60)], []),
                ('attack-controls', [(0, 96, 60)], [(12, 7, 60), (38, 7, 90)]),
                ('attack-separate', [(0, 19, 60), (24, 31, 60), (60, 193, 64)], []),
                ('attack-adjacent', [(0, 7, 60), (7, 5, 60), (12, 12, 60)], [])]:
            self.convert(name, notes, controls=controls)
            raw = WORK/(name+'.pcm')
            run = subprocess.run([str(reference), str(WORK/(name+'.spc')), str(raw), '4'],
                capture_output=True, timeout=30, creationflags=HIDDEN)
            self.assertEqual(run.returncode, 0)
            trace = Path(str(raw)+'.trace.csv')
            with trace.open() as stream:
                attacks = [int(v) for _, register, v in csv.reader(stream) if int(register)==0x4c and int(v)]
            self.assertEqual(sum(v.bit_count() for v in attacks), len(notes), name)
            raw.unlink();trace.unlink()

if __name__ == '__main__':
    before = hashlib.sha256(BANK.read_bytes()).hexdigest()
    prefix = 'reference-' if args.reference_exe else ''
    with (WORK/(prefix+'regression.log')).open('w', encoding='utf-8') as log:
        suite = unittest.defaultTestLoader.loadTestsFromTestCase(MidiTiming)
        if args.reference_exe:
            suite.addTest(MidiDriver('test_driver_does_not_retrigger_sustain_fragments'))
        result = unittest.TextTestRunner(stream=log, verbosity=2).run(suite)
    if hashlib.sha256(BANK.read_bytes()).hexdigest() != before:
        raise RuntimeError('Source bank changed')
    report = dict(tests=result.testsRun, failures=len(result.failures), errors=len(result.errors),
        passed=result.wasSuccessful(), source_bank_unchanged=True,
        independent_driver_checked=bool(args.reference_exe),
        cli_sha256=hashlib.sha256(CLI.read_bytes()).hexdigest(),
        engine_sha256=hashlib.sha256(ENGINE.read_bytes()).hexdigest(),
        bank_sha256=before, test_source_sha256=hashlib.sha256(Path(__file__).read_bytes()).hexdigest())
    if args.reference_exe:
        report['reference_sha256'] = hashlib.sha256(args.reference_exe.read_bytes()).hexdigest()
    (WORK/(prefix+'regression.json')).write_text(json.dumps(report, indent=2)+'\n', encoding='utf-8')
    print(json.dumps({k: v for k, v in report.items() if not k.endswith('_sha256')}))
    raise SystemExit(0 if result.wasSuccessful() else 1)
