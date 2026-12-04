"""Windows process-owned audio lifetime and non-owned-file rejection controls."""
import ctypes
from ctypes import wintypes
import json
import os
from pathlib import Path
import subprocess
import tempfile
import queue
import threading
import unittest

ROOT = Path(__file__).resolve().parents[1]
ENGINE = ROOT / 'build/win-x64/bin/gtb-engine.exe'
BANK = Path(os.environ.get('GTB_SOUNDBANK', str(ROOT.parents[1] / 'Music Sources/SPC/08 Hamlet.spc')))


def shared_read(path):
  kernel = ctypes.WinDLL('kernel32', use_last_error=True)
  kernel.CreateFileW.argtypes = [wintypes.LPCWSTR, wintypes.DWORD, wintypes.DWORD,
      wintypes.LPVOID, wintypes.DWORD, wintypes.DWORD, wintypes.HANDLE]
  kernel.CreateFileW.restype = wintypes.HANDLE
  kernel.ReadFile.argtypes = [wintypes.HANDLE, wintypes.LPVOID, wintypes.DWORD,
      ctypes.POINTER(wintypes.DWORD), wintypes.LPVOID]
  kernel.CloseHandle.argtypes = [wintypes.HANDLE]
  handle = kernel.CreateFileW(str(path), 0x80000000, 7, None, 3, 0, None)
  if handle == wintypes.HANDLE(-1).value:
    raise RuntimeError('Shared audio read failed')
  try:
    data = ctypes.create_string_buffer(200000)
    count = wintypes.DWORD()
    if not kernel.ReadFile(handle, data, len(data), ctypes.byref(count), None):
      raise RuntimeError('Shared audio read failed')
    return data.raw[:count.value]
  finally:
    kernel.CloseHandle(handle)


@unittest.skipUnless(os.name == 'nt', 'Windows retained-file-handle contract')
class RenderLifetimeTests(unittest.TestCase):
  def setUp(self):
    self.assertTrue(ENGINE.is_file() and BANK.is_file(), 'Required engine/bank missing')
    self.temp = tempfile.TemporaryDirectory(prefix='render-lifetime-', dir=ROOT / 'build/test-artifacts')
    self.addCleanup(self.temp.cleanup)
    self.directory = Path(self.temp.name).resolve()
    self.child = subprocess.Popen([str(ENGINE)], stdin=subprocess.PIPE, stdout=subprocess.PIPE,
        stderr=subprocess.DEVNULL, text=True, creationflags=subprocess.CREATE_NO_WINDOW,
        env=dict(os.environ, GTB_SOUNDBANK=str(BANK), GTB_RENDER_LIFETIME='process',
                 TEMP=str(self.directory), TMP=str(self.directory)))
    self.responses = queue.Queue()
    def read():
      try:
        for line in self.child.stdout:
          self.responses.put(line)
      finally:
        self.responses.put(None)
    self.reader = threading.Thread(target=read, daemon=True)
    self.reader.start()
    self.addCleanup(self.stop_engine)
    self.assertTrue(self.request(cmd='open', path=str(BANK)).get('ok'), 'Open failed')

  def stop_engine(self):
    if self.child.poll() is None:
      self.child.kill()  # Exact retained test-process handle; never a PID tree.
      self.child.wait(timeout=5)
    self.child.stdin.close()
    self.reader.join(timeout=2)
    self.assertFalse(self.reader.is_alive(), 'Response reader survived engine exit')
    self.child.stdout.close()

  def request(self, **request):
    self.child.stdin.write(json.dumps(request) + '\n')
    self.child.stdin.flush()
    try:
      line = self.responses.get(timeout=15)
    except queue.Empty:
      raise RuntimeError('Engine response deadline expired') from None
    if line is None:
      raise RuntimeError('Engine exited before response')
    return json.loads(line)

  def preview(self, pitch):
    reply = self.request(cmd='previewKey', pitch=pitch, program=3)
    self.assertTrue(reply.get('ok'), 'Preview failed')
    path = Path(reply['wav'])
    self.assertTrue(path.parent.resolve() == self.directory, 'Render escaped test container')
    self.assertTrue(path.name.startswith('gtb-render-'), 'Render missed desktop asset allowlist')
    return path

  def test_read_immutable_release_and_unowned_rejection(self):
    first = self.preview(60)
    before = shared_read(first)
    self.assertEqual(before[:4], b'RIFF')
    second = self.preview(72)
    self.assertTrue(first != second, 'Preview path reused')
    self.assertEqual(shared_read(first), before)
    self.assertNotEqual(shared_read(second), before)
    with self.assertRaises(PermissionError):
      first.write_bytes(b'invalid overwrite')
    unrelated = self.directory / 'unrelated.wav'
    unrelated.write_bytes(b'preserve unrelated file')
    self.assertFalse(self.request(cmd='releaseRender', path=str(unrelated)).get('ok'))
    self.assertEqual(unrelated.read_bytes(), b'preserve unrelated file')
    exported = self.directory / 'export.wav'
    self.assertTrue(self.request(cmd='render', seconds=1, path=str(exported)).get('ok'))
    export_before = exported.read_bytes()
    self.assertFalse(self.request(cmd='releaseRender', path=str(exported)).get('ok'))
    self.assertEqual(exported.read_bytes(), export_before)
    self.assertTrue(self.request(cmd='releaseRender', path=str(first)).get('ok'))
    self.assertFalse(first.exists(), 'Released render survived')
    self.assertFalse(self.request(cmd='releaseRender', path=str(first)).get('ok'))
    self.assertTrue(second.exists(), 'Release affected another render')

  def test_graceful_exit_removes_retained_render(self):
    path = self.preview(60)
    self.child.stdin.close()
    self.assertEqual(self.child.wait(timeout=5), 0)
    self.assertFalse(path.exists(), 'Graceful exit left owned render')

  def test_streamed_mp3_export_and_bitrate_rejection(self):
    exported = self.directory / 'export.mp3'
    self.assertTrue(self.request(cmd='renderMp3', seconds=1, path=str(exported)).get('ok'),
                    'Required MP3 encoder/export failed')
    before = exported.read_bytes()
    self.assertGreater(len(before), 1000)
    self.assertFalse(self.request(cmd='renderMp3', seconds=1, path=str(exported),
                                 bitrate='192k & exit 0').get('ok'))
    self.assertEqual(exported.read_bytes(), before)
    self.assertFalse(self.request(cmd='releaseRender', path=str(exported)).get('ok'))
    self.assertEqual(exported.read_bytes(), before)
    self.assertFalse(any(p.suffix == '.wav' for p in self.directory.iterdir()),
                     'MP3 export left a WAV intermediate')

  def test_forced_exit_removes_retained_render(self):
    path = self.preview(60)
    self.child.kill()
    self.child.wait(timeout=5)
    self.assertFalse(path.exists(), 'Forced exit left owned render')


if __name__ == '__main__':
  unittest.main()
