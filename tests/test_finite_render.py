"""Synthetic finite/looping renderer controls; no tester song or ROM is bundled."""
import hashlib
import json
import math
import os
from pathlib import Path
import struct
import subprocess
import tempfile
import unittest
import wave

ROOT = Path(__file__).resolve().parents[1]
ENGINE = Path(os.environ.get('GTB_TEST_ENGINE', ROOT / 'build/win-x64/bin/gtb-engine.exe'))


def assembly(looping):
  end = '$16\ndw melody' if looping else '$17'
  return ('.base $0D20\ndw voice,empty,empty,empty,empty,empty,empty,empty\n'
      'voice: db $05,$02,$00,$08,$03,$09,$04,$07,$7F,$18,$C0\n'
      'melody: db $81,$83,$85,' + end + '\nempty: db $17\n')


def read_pcm(path):
  with wave.open(str(path), 'rb') as stream:
    if (stream.getnchannels(), stream.getsampwidth(), stream.getframerate()) != (2, 2, 32000):
      raise RuntimeError('finite-render-format-invalid')
    frames = stream.getnframes()
    payload = stream.readframes(frames)
  return frames, payload


def rms(payload):
  values = struct.unpack('<' + 'h' * (len(payload) // 2), payload)
  return math.sqrt(sum(value * value for value in values) / len(values))


class FiniteRenderTests(unittest.TestCase):
  @classmethod
  def setUpClass(cls):
    cls.bank = Path(os.environ.get('GTB_SOUNDBANK',
        ROOT.parents[1] / 'Music Sources/SPC/08 Hamlet.spc')).resolve()
    cls.retain_output = bool(os.environ.get('GTB_TEST_FINITE_OUTPUT'))
    cls.output = Path(os.environ.get('GTB_TEST_FINITE_OUTPUT', ROOT / 'build/test-artifacts')).resolve()
    if not ENGINE.is_file() or not cls.bank.is_file() or not cls.output.is_dir():
      raise RuntimeError('finite-render-required-engine-bank-or-output-missing')
    if cls.retain_output and any(cls.output.iterdir()):
      raise RuntimeError('finite-render-output-must-be-empty')
    if subprocess.run(['git', 'check-ignore', '-q', str(cls.output / 'finite.wav')],
        cwd=ROOT, capture_output=True).returncode:
      raise RuntimeError('finite-render-output-must-be-private')
    cls.inputs = {path: hashlib.sha256(path.read_bytes()).hexdigest() for path in (ENGINE, cls.bank)}
    cls.owned = []

  @classmethod
  def tearDownClass(cls):
    try:
      if any(hashlib.sha256(path.read_bytes()).hexdigest() != digest for path, digest in cls.inputs.items()):
        raise RuntimeError('finite-render-input-mutated')
    finally:
      if not cls.retain_output:
        for path in cls.owned:
          path.unlink(missing_ok=True)  # Exact uniquely reserved files only; no directory walk.

  def output_file(self, name):
    with tempfile.NamedTemporaryFile(prefix='gtb-finite-' + Path(name).stem + '-',
        suffix=Path(name).suffix, dir=self.output, delete=False) as stream:
      path = Path(stream.name)
    self.owned.append(path)
    path.unlink()  # Remove only the empty placeholder this test just created.
    return path

  def run_requests(self, requests):
    for request in requests:
      if request.get('path'):
        path = Path(request['path'])
        self.assertTrue(path.parent == self.output and not path.exists(), 'Unsafe or reused test output')
    result = subprocess.run([str(ENGINE)],
        input=''.join(json.dumps(request) + '\n' for request in requests), capture_output=True,
        text=True, timeout=30, env=dict(os.environ, GTB_SOUNDBANK=str(self.bank)),
        creationflags=subprocess.CREATE_NO_WINDOW if os.name == 'nt' else 0)
    replies = [json.loads(line) for line in result.stdout.splitlines()]
    self.assertTrue(result.returncode == 0 and len(replies) == len(requests) and
        all(reply.get('ok') for reply in replies), 'Finite render engine transaction failed')
    return replies

  def test_finite_ending_and_render_prefix(self):
    short, long = self.output_file('finite-short.wav'), self.output_file('finite-long.wav')
    replies = self.run_requests([dict(cmd='importAsm', asm=assembly(False)),
        dict(cmd='render', seconds=2, path=str(short)), dict(cmd='render', seconds=4, path=str(long))])
    self.assertFalse(any('songLoop' in track for track in replies[0]['state']['tracks']))
    short_frames, short_pcm = read_pcm(short)
    long_frames, long_pcm = read_pcm(long)
    self.assertEqual((short_frames, long_frames), (64000, 128000))
    self.assertTrue(short_pcm == long_pcm[:len(short_pcm)], 'Long render changed earlier PCM')
    self.assertGreater(rms(long_pcm[:32000 * 4]), 20, 'Finite control never sounded')
    self.assertLess(rms(long_pcm[3 * 32000 * 4:]), 2, 'Finite song unexpectedly continued or restarted')

  def test_explicit_loop_stays_audible(self):
    path = self.output_file('loop.wav')
    replies = self.run_requests([dict(cmd='importAsm', asm=assembly(True)),
        dict(cmd='render', seconds=4, path=str(path))])
    self.assertTrue(any('songLoop' in track for track in replies[0]['state']['tracks']))
    frames, payload = read_pcm(path)
    self.assertEqual(frames, 128000)
    self.assertGreater(rms(payload[3 * 32000 * 4:]), 20, 'Looping control stopped prematurely')

  def test_finite_session_reopen_preserves_pcm(self):
    before, after, session = [self.output_file(name) for name in ('before.wav', 'after.wav', 'finite.gtb')]
    # openSession reads the file just created in this transaction, not an existing input.
    requests = [dict(cmd='importAsm', asm=assembly(False)),
        dict(cmd='render', seconds=4, path=str(before)), dict(cmd='saveSession', path=str(session)),
        dict(cmd='openSession', path=str(session)), dict(cmd='render', seconds=4, path=str(after))]
    replies = self.run_requests(requests)
    self.assertFalse(any('songLoop' in track for track in replies[3]['state']['tracks']))
    self.assertTrue(read_pcm(before) == read_pcm(after), 'Session reopening changed finite-song PCM')


if __name__ == '__main__':
  unittest.main()
