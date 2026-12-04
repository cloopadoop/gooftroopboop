"""Synthetic end-to-end portable assembly controls. Never publishes or certifies source payloads."""
import hashlib
import io
import json
import os
from pathlib import Path
import shutil
import subprocess
import tarfile
import tempfile
import unittest
import zipfile

ROOT = Path(__file__).resolve().parents[1]


class PortableAssemblyTests(unittest.TestCase):
  def setUp(self):
    self.temporary=tempfile.TemporaryDirectory(prefix='portable-control-',dir=ROOT/'build/test-artifacts')
    self.addCleanup(self.temporary.cleanup)
    self.root=Path(self.temporary.name)
    self.studio=self.root/'studio'
    binary=self.studio/'src-tauri/target/release'
    sidecars=self.studio/'src-tauri/bin'
    for p in [binary,sidecars,self.studio/'public/fonts',self.studio/'package-notices']:
      p.mkdir(parents=True,exist_ok=True)
    shutil.copy2(ROOT/'studio/make-portable.cmd',self.studio/'make-portable.cmd')
    (self.root/'LICENSE').write_text('Synthetic product license fixture.\n')
    (self.studio/'BETA-NOTES.md').write_text('Synthetic product usage fixture.\n')
    (self.studio/'public/fonts/LICENSE.txt').write_text('Synthetic font license fixture.\n')
    (self.studio/'package-notices/THIRD-PARTY-NOTICES.txt').write_text('Synthetic third-party notice fixture.\n')
    (self.studio/'package-notices/SOURCE-AND-RELINKING.md').write_text('Synthetic replacement instructions.\n')
    (self.studio/'src-tauri/tauri.conf.json').write_text(json.dumps(dict(version='0.0.0-test')))
    (binary/'goof-troop-boop.exe').write_bytes(b'synthetic-application-copy-control')
    for name in ['gtb-engine.exe','Qt6Core.dll','GTBoop-cli.exe']:
      (sidecars/name).write_bytes(('synthetic-copy-control-'+name).encode())
    self.app_source=self.root/'application.zip'
    with zipfile.ZipFile(self.app_source,'w') as z:
      z.writestr('README.txt','Synthetic source-copy fixture; not corresponding product source.')
    self.qt_source=self.root/'qt.tar.gz'
    with tarfile.open(self.qt_source,'w:gz') as t:
      data=b'Synthetic source-copy fixture; not Qt source.'
      member=tarfile.TarInfo('README.txt');member.size=len(data);t.addfile(member,io.BytesIO(data))
    self.environment=dict(os.environ,GTB_APP_SOURCE_ARCHIVE=str(self.app_source),
      GTB_QT_SOURCE_ARCHIVE=str(self.qt_source))
    self.environment.pop('GTB_PRODUCT_LICENSE',None)

  def run_package(self,env=None):
    result=subprocess.run(['cmd','/d','/c','make-portable.cmd'],cwd=self.studio,
      env=env or self.environment,capture_output=True,timeout=45,
      creationflags=getattr(subprocess,'CREATE_NO_WINDOW',0))
    return result,(self.studio/'make-portable.log').read_bytes()

  def test_missing_corresponding_sources_refuses_before_copying(self):
    for variable in ['GTB_APP_SOURCE_ARCHIVE','GTB_QT_SOURCE_ARCHIVE']:
      with self.subTest(variable=variable):
        env=dict(self.environment);env.pop(variable,None)
        result,log=self.run_package(env)
        self.assertNotEqual(result.returncode,0)
        self.assertFalse((self.studio/'dist-portable').exists())
        self.assertNotIn(str(self.root).encode(),log)

  def test_complete_assembly_preserves_notices_sources_and_runtime_layout(self):
    result,log=self.run_package()
    self.assertEqual(result.returncode,0,'Portable synthetic assembly failed; inspect runner log')
    archive=self.studio/'dist-portable/GoofTroopBoop-0.0.0-test-portable.zip'
    self.assertTrue(archive.is_file())
    with zipfile.ZipFile(archive) as z:
      files=set(z.namelist());prefix='Goof Troop Boop/'
      for name in ['LICENSE.txt','LICENSE-RobotoMono.txt','THIRD-PARTY-NOTICES.txt',
          'SOURCE-AND-RELINKING.md','gooftroopboop-source.zip','qtbase-source.tar.gz']:
        self.assertIn(prefix+name,files)
      for name in ['vcruntime140.dll','vcruntime140_1.dll']:
        self.assertEqual(z.read(prefix+name),z.read(prefix+'bin/'+name))
      self.assertEqual(z.read(prefix+'gooftroopboop-source.zip'),self.app_source.read_bytes())
      self.assertEqual(z.read(prefix+'qtbase-source.tar.gz'),self.qt_source.read_bytes())
      self.assertFalse(any(name.endswith(('soundbank.spc','ffmpeg.exe')) for name in files))
    self.assertNotIn(str(self.root).encode(),log)

  def test_existing_output_is_preserved(self):
    output=self.studio/'dist-portable';output.mkdir()
    sentinel=output/'user-file.txt';sentinel.write_text('preserve this output')
    before=hashlib.sha256(sentinel.read_bytes()).hexdigest()
    result,_=self.run_package()
    self.assertNotEqual(result.returncode,0)
    self.assertEqual(hashlib.sha256(sentinel.read_bytes()).hexdigest(),before)
    self.assertEqual(list(output.iterdir()),[sentinel])


if __name__=='__main__':
  unittest.main()
