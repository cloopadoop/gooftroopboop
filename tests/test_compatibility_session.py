"""Session policy protocol regression; uses a caller-supplied local sound bank."""
import base64
import json
import os
from pathlib import Path
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]
ENGINE = Path(os.environ.get("GTB_TEST_ENGINE", ROOT / "build/win-x64/bin/gtb-engine.exe"))
BANK = Path(os.environ.get("GTB_SOUNDBANK", ROOT.parents[1] / "Music Sources/SPC/08 Hamlet.spc"))


class CompatibilitySession(unittest.TestCase):
    def test_explicit_patch_playback_save_reopen_and_stock_restore(self):
        owned = []
        try:
            for suffix in (".gtb", ".spc", ".spc", ".wav", ".wav"):
                with tempfile.NamedTemporaryFile(dir=ROOT / "build", prefix="compatibility-roundtrip-",
                                                 suffix=suffix, delete=False) as stream:
                    owned.append(Path(stream.name))
            policy = {"mode": "early-capcom-v1", "sourceProfile": "final-fight",
                      "headerVolume": 88, "channelMode": "stereo"}
            asm = ".base $0D20\ndw track,track,track,track,track,track,track,track\ntrack: db $08,$00,$81,$17\n"
            requests = [
                {"cmd": "importAsm", "asm": asm},
                {"cmd": "setCompatibility", "compatibility": policy},
                {"cmd": "render", "seconds": 1, "path": str(owned[3])},
                {"cmd": "saveSession", "path": str(owned[0])},
                {"cmd": "save", "path": str(owned[1])},
                {"cmd": "openSession", "path": str(owned[0])},
                {"cmd": "render", "seconds": 1, "path": str(owned[4])},
                {"cmd": "exportRom", "path": str(owned[1])},
                {"cmd": "setCompatibility", "compatibility": {"mode": "stock"}},
                {"cmd": "save", "path": str(owned[2])},
                {"cmd": "setCompatibility", "compatibility": dict(policy, headerVolume=-1)},
                {"cmd": "state"},
                {"cmd": "setCompatibility", "compatibility": policy},
                {"cmd": "state"},
                {"cmd": "addSetting", "track": 0, "tick": 0, "type": "lfo", "value": 4, "value2": 1},
                {"cmd": "state"},
                {"cmd": "setNote", "track": 0, "note": 0, "pitch": 62, "len": 24},
                {"cmd": "undo"},
                {"cmd": "redo"},
                {"cmd": "undo"},
            ]
            env = dict(os.environ, GTB_SOUNDBANK=str(BANK))
            result = subprocess.run([str(ENGINE)], input="".join(json.dumps(r) + "\n" for r in requests),
                                    text=True, capture_output=True, timeout=90, cwd=ROOT, env=env)
            self.assertEqual(result.returncode, 0)
            replies = [json.loads(line) for line in result.stdout.splitlines()]
            self.assertEqual(len(replies), len(requests))
            for index, reply in enumerate(replies):
                self.assertEqual(reply["ok"], index not in (7, 10, 14), f"request {index}: {reply.get('error')}")
            self.assertEqual(replies[1]["state"]["compatibility"], policy)
            self.assertEqual(replies[5]["state"]["compatibility"], policy)
            self.assertEqual(replies[11]["state"]["compatibility"], {"mode": "stock"})
            document = json.loads(owned[0].read_text())
            self.assertEqual(document["compatibility"], policy)
            stock = base64.b64decode(document["spcBase64"])
            patched = owned[1].read_bytes()
            self.assertEqual(stock, owned[2].read_bytes())
            self.assertNotEqual(patched[0x3c0:0xdf7], stock[0x3c0:0xdf7])
            self.assertNotEqual(patched[0x3a00:0x3df3], stock[0x3a00:0x3df3])
            self.assertIn("no ROM", replies[7]["error"])
            self.assertEqual(owned[3].read_bytes(), owned[4].read_bytes())
            self.assertEqual(replies[13]["state"]["budget"]["total"], 0x3900 - 0x0d20)
            self.assertEqual(replies[15]["state"], replies[13]["state"])
            self.assertIn("LFO subtype", replies[14]["error"])
            self.assertEqual(replies[17]["state"]["tracks"], replies[13]["state"]["tracks"])
            self.assertEqual(replies[18]["state"]["tracks"], replies[16]["state"]["tracks"])
            self.assertEqual(replies[19]["state"]["tracks"], replies[13]["state"]["tracks"])
        finally:
            for path in owned:
                path.unlink(missing_ok=True)

    def test_policy_load_save_and_rejection_preserves_current_song(self):
        self.assertTrue(ENGINE.is_file(), "engine must be built")
        self.assertTrue(BANK.is_file(), "local sound bank is required")
        owned = []

        def document(value):
            with tempfile.NamedTemporaryFile(mode="w", encoding="utf-8", suffix=".gtb",
                                             prefix="compatibility-test-", dir=ROOT / "build",
                                             delete=False) as stream:
                owned.append(Path(stream.name))
                json.dump(value, stream)
            return str(owned[-1])

        def run(requests):
            result = subprocess.run([str(ENGINE)], input="".join(json.dumps(r) + "\n" for r in requests),
                                    text=True, capture_output=True, timeout=60, cwd=ROOT)
            self.assertEqual(result.returncode, 0, "engine must remain alive")
            replies = [json.loads(line) for line in result.stdout.splitlines()]
            self.assertEqual(len(replies), len(requests))
            return replies

        try:
            original = {"format": "gtb-session", "version": 1,
                        "spcBase64": base64.b64encode(BANK.read_bytes()).decode("ascii")}
            legacy = document(original)
            stock = document(dict(original, compatibility={"mode": "stock"}))
            output = document({})
            replies = run([{"cmd": "openSession", "path": legacy},
                           {"cmd": "saveSession", "path": output},
                           {"cmd": "openSession", "path": stock}])
            self.assertTrue(all(r["ok"] for r in replies))
            self.assertEqual(replies[0]["state"]["compatibility"], {"mode": "stock"})
            self.assertEqual(json.loads(Path(output).read_text())["compatibility"], {"mode": "stock"})

            early = {"mode": "early-capcom-v1", "sourceProfile": "final-fight",
                     "headerVolume": 88, "channelMode": "stereo"}
            invalid = [None, [], False, {"mode": "automatic"}, {"mode": "stock", "extra": 1},
                       dict(early, sourceProfile="unsupported"), dict(early, headerVolume=True),
                       dict(early, headerVolume=-1), dict(early, channelMode="automatic")]
            requests = [{"cmd": "openSession", "path": legacy}, {"cmd": "state"}]
            for policy in invalid:
                requests.extend([{"cmd": "openSession", "path": document(dict(original, compatibility=policy))},
                                 {"cmd": "state"}])
            for malformed in [[], None, {"format": False}]:
                requests.extend([{"cmd": "openSession", "path": document(malformed)}, {"cmd": "state"}])
            replies = run(requests)
            self.assertTrue(replies[0]["ok"])
            before = replies[1]["state"]
            for index in range(2, len(replies), 2):
                self.assertFalse(replies[index]["ok"])
                self.assertTrue(replies[index + 1]["ok"])
                self.assertEqual(replies[index + 1]["state"], before)
        finally:
            for path in owned:
                path.unlink(missing_ok=True)


if __name__ == "__main__":
    unittest.main()
