"""Guard desktop build helpers against embedding or echoing build-machine paths."""
from pathlib import Path
import json
import os
import re
import subprocess
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[1]


class ReleasePathPolicy(unittest.TestCase):
  def source(self, relative):
    path = ROOT / 'studio' / relative
    self.assertTrue(path.is_file(), 'Required desktop build helper missing')
    return path.read_text(encoding='utf-8')

  def test_packaged_build_remaps_before_compilation(self):
    text = self.source('build-release.cmd')
    flag = '--remap-path-prefix=%USERPROFILE%=~'
    self.assertIn(flag, text)
    self.assertLess(text.index(flag), text.index('build --release'))

  def test_release_test_uses_same_remapping(self):
    text = self.source('tests-tauri/release.cmd')
    flag = '--remap-path-prefix=%USERPROFILE%=~'
    self.assertIn(flag, text)
    self.assertLess(text.index(flag), text.index('call tests-tauri\\run.cmd'))

  def test_direct_cargo_build_enables_production_protocol(self):
    text = self.source('build-release.cmd')
    self.assertRegex(text, r'build --release --features tauri/custom-protocol')

  def test_helpers_do_not_echo_resolved_remapping_flags(self):
    for name in ('build-release.cmd', 'tests-tauri/release.cmd'):
      text = self.source(name)
      self.assertFalse(re.search(r'^\s*echo\b[^\r\n]*%RUSTFLAGS%', text, re.IGNORECASE | re.MULTILINE),
          'Resolved source-path remapping must not be echoed')

  def test_distribution_never_bundles_private_soundbank(self):
    text = self.source('make-portable.cmd')
    copy_lists = re.findall(r'for %%F in \(([^)]*)\) do call :copy', text, re.IGNORECASE)
    self.assertTrue(copy_lists, 'Portable copy allowlists missing')
    self.assertNotIn('soundbank.spc', ' '.join(copy_lists).lower())
    self.assertNotRegex(text, r'(?im)^\s*call :copy[^\r\n]*soundbank\.spc')
    config = json.loads(self.source('src-tauri/tauri.conf.json'))
    resources = config['bundle']['resources']
    self.assertNotIn('bin/soundbank.spc', resources)
    self.assertNotIn('bin/soundbank.spc', resources.values())
    # The package explains that the sounds come from the user's own ROM.
    self.assertIn('builds the instrument sounds from it', text)

  def test_sidecar_setup_never_stages_soundbanks(self):
    text = self.source('populate-sidecars.cmd')
    self.assertNotRegex(text, r'(?im)^\s*(call :copy|copy)\b[^\r\n]*\.spc')
    self.assertNotIn('SPC_FALLBACK', text)
    self.assertIn('if defined GTB_ENGINE_BIN set "ENGINE_BIN=%GTB_ENGINE_BIN%"', text)

  def test_sidecar_runtime_source_and_logging_are_fail_closed(self):
    text = self.source('populate-sidecars.cmd')
    self.assertNotRegex(text, r'(?im)^\s*[^\r\n]*set "VCRT=[^\r\n]*System32')
    self.assertNotRegex(text, r'(?im)^\s*echo[^\r\n]*(%ENGINE_BIN%|%DEST%|%VCRT%|%~1)')
    self.assertIn('if not exist "%VSWHERE%" goto :find_vcrt_done', text)
    self.assertIn('VC++ runtime DLLs not found in a Visual Studio redist.', text)

  def test_engine_runner_requires_explicit_private_fixtures(self):
    text = (ROOT / 'run-tests.cmd').read_text(encoding='utf-8')
    for variable in ('GTB_SOUNDBANK', 'GTB_TEST_ROM'):
      marker = 'if not defined ' + variable + ' ('
      self.assertIn(marker, text)
      self.assertLess(text.index(marker), text.index('echo [1/5]'))
      self.assertIn('exit /b 1', text[text.index(marker):text.index(')', text.index(marker))])
      self.assertIn('if not exist "%' + variable + '%" (', text)
      self.assertNotRegex(text, r'(?im)^\s*if not defined ' + variable + r'\s+set\b')

  @unittest.skipUnless(os.name == 'nt', 'Windows batch execution control')
  def test_engine_runner_rejects_missing_inputs_before_lanes(self):
    environment = {key: value for key, value in os.environ.items()
        if key.upper() not in ('GTB_SOUNDBANK', 'GTB_TEST_ROM')}
    missing = ROOT / 'tests' / 'missing-fixture-control-do-not-create.spc'
    self.assertFalse(missing.exists(), 'Missing-input control path already exists')
    cases = ({}, {'GTB_SOUNDBANK': str(missing)},
        {'GTB_SOUNDBANK': str(ROOT / 'LICENSE')},
        {'GTB_SOUNDBANK': str(ROOT / 'LICENSE'), 'GTB_TEST_ROM': str(missing)})
    handle, log = tempfile.mkstemp(prefix='gtb-fixture-control-', suffix='.log')
    os.close(handle)
    try:
      for settings in cases:
        result = subprocess.run(['cmd', '/d', '/c', 'run-tests.cmd'], cwd=ROOT,
            env=dict(environment, GTB_ENGINE_TEST_LOG=log, **settings),
            capture_output=True, timeout=15, creationflags=subprocess.CREATE_NO_WINDOW)
        self.assertNotEqual(result.returncode, 0, 'Missing fixture accepted')
        self.assertNotIn(b'[1/5]', result.stdout, 'Tests started before fixture validation')
        self.assertIn(b'ERROR:', result.stdout, 'Input failure not reported')
    finally:
      Path(log).unlink()

  @unittest.skipUnless(os.name == 'nt', 'Windows batch execution control')
  def test_engine_runner_rejects_unwritable_log(self):
    environment = dict(os.environ, GTB_ENGINE_TEST_LOG=str(ROOT / 'tests'))
    result = subprocess.run(['cmd', '/d', '/c', 'run-tests.cmd'], cwd=ROOT,
        env=environment, capture_output=True, timeout=15, creationflags=subprocess.CREATE_NO_WINDOW)
    self.assertNotEqual(result.returncode, 0, 'Unwritable log returned success')
    self.assertIn(b'ERROR: cannot open engine test log.', result.stdout)
    self.assertNotIn(b'[1/5]', result.stdout)

  def test_portable_output_is_preserved(self):
    text = self.source('make-portable.cmd')
    self.assertNotRegex(text, r'(?im)^\s*(rmdir|rd|del|erase)\b[^\r\n]*dist-portable')
    guard = 'if exist "%PORTABLE_ROOT%" ('
    self.assertIn(guard, text)
    self.assertLess(text.index(guard), text.index('mkdir "%OUT%\\bin"'))
    block = text[text.index(guard):text.index('mkdir "%OUT%\\bin"')]
    self.assertIn('goto :fail', block)

  def test_portable_notices_are_required_before_copying(self):
    text = self.source('make-portable.cmd')
    for marker in ('if not exist "%PRODUCT_LICENSE%" (',
        'if not exist "public\\fonts\\LICENSE.txt" (',
        'if not exist "package-notices\\THIRD-PARTY-NOTICES.txt" (',
        'if not exist "package-notices\\SOURCE-AND-RELINKING.md" (',
        'if not defined GTB_APP_SOURCE_ARCHIVE (',
        'if not defined GTB_QT_SOURCE_ARCHIVE ('):
      self.assertIn(marker, text)
      self.assertLess(text.index(marker), text.index('mkdir "%OUT%\\bin"'))
      block = text[text.index(marker):text.index(')', text.index(marker))]
      self.assertIn('goto :fail', block)
    for destination in ('LICENSE.txt', 'LICENSE-RobotoMono.txt', 'THIRD-PARTY-NOTICES.txt',
        'SOURCE-AND-RELINKING.md','gooftroopboop-source.zip','qtbase-source.tar.gz'):
      self.assertIn(f'"%OUT%\\{destination}"', text)

  def test_product_license_override_is_checked_before_copying(self):
    text = self.source('make-portable.cmd')
    override = 'if defined GTB_PRODUCT_LICENSE set "PRODUCT_LICENSE=%GTB_PRODUCT_LICENSE%"'
    guard = 'if not exist "%PRODUCT_LICENSE%" ('
    self.assertIn(override, text)
    self.assertLess(text.index(override), text.index(guard))
    self.assertLess(text.index(guard), text.index('mkdir "%OUT%\\bin"'))


if __name__ == '__main__':
  unittest.main()
