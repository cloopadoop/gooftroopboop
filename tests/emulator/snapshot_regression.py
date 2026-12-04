"""Optional SPC snapshot controls using a caller-supplied private ROM/output directory."""
import argparse
import csv
import hashlib
import os
from pathlib import Path
import subprocess


def main():
  parser = argparse.ArgumentParser(description=__doc__)
  parser.add_argument('--rom', type=Path, required=True)
  parser.add_argument('--out', type=Path, required=True)
  parser.add_argument('--exe', type=Path, default=Path(__file__).parent / 'build/Release/cpu_playback.exe')
  args = parser.parse_args()
  if not args.out.is_dir() or any(args.out.iterdir()):
    raise ValueError('Supply an existing empty private output directory')
  before = hashlib.sha256(args.rom.read_bytes()).digest()
  env = {k: v for k, v in os.environ.items() if not k.startswith('GTB_PLAYBACK_')}
  controls = 0
  def run(name, settings, expected):
    nonlocal controls
    controls += 1
    result = subprocess.run([str(args.exe.resolve()), str(args.rom.resolve()),
                             str(args.out / (name + '.wav')), str(args.out / (name + '.csv')),
                             '240', '255'], env=dict(env, **settings), capture_output=True, timeout=90)
    if (result.returncode == 0) != expected:
      raise AssertionError('Snapshot control failed: ' + name)
    if not expected and any((args.out / (name + suffix)).exists() for suffix in ('.wav', '.csv')):
      raise AssertionError('Rejected observation created primary outputs: ' + name)
  target = args.out / 'capture.spc'
  run('baseline', {}, True)
  run('capture', dict(GTB_PLAYBACK_SPC_PATH=str(target), GTB_PLAYBACK_SPC_FRAME='220'), True)
  data = target.read_bytes()
  if len(data) != 66048 or not data.startswith(b'SNES-SPC700 Sound File Data'):
    raise AssertionError('Invalid SPC capture')
  if (args.out / 'baseline.wav').read_bytes() != (args.out / 'capture.wav').read_bytes():
    raise AssertionError('Snapshot changed playback')
  states = args.out / 'apu-state.csv'
  run('state', dict(GTB_PLAYBACK_APU_STATE_PATH=str(states)), True)
  with states.open(newline='') as stream:
    rows = list(csv.DictReader(stream))
  if len(rows) != 240 or [int(r['frame']) for r in rows] != list(range(240)):
    raise AssertionError('State trace frame bounds invalid')
  if any(len(r) != 62 or any(not v.isdecimal() for v in r.values()) for r in rows):
    raise AssertionError('State trace schema or numeric fields invalid')
  if (args.out / 'baseline.wav').read_bytes() != (args.out / 'state.wav').read_bytes():
    raise AssertionError('State observation changed playback')
  state_data = states.read_bytes()
  run('state-existing', dict(GTB_PLAYBACK_APU_STATE_PATH=str(states)), False)
  run('state-empty', dict(GTB_PLAYBACK_APU_STATE_PATH=''), False)
  run('state-rom-alias', dict(GTB_PLAYBACK_APU_STATE_PATH=str(args.rom.resolve())), False)
  if states.read_bytes() != state_data:
    raise AssertionError('Existing state trace changed')
  run('existing', dict(GTB_PLAYBACK_SPC_PATH=str(target), GTB_PLAYBACK_SPC_FRAME='220'), False)
  if target.read_bytes() != data:
    raise AssertionError('Existing snapshot changed')
  missing = str(args.out / 'must-not-exist.spc')
  for name, settings in [
      ('path-only', dict(GTB_PLAYBACK_SPC_PATH=missing)),
      ('frame-only', dict(GTB_PLAYBACK_SPC_FRAME='220')),
      ('out-of-range', dict(GTB_PLAYBACK_SPC_PATH=missing, GTB_PLAYBACK_SPC_FRAME='240')),
      ('negative', dict(GTB_PLAYBACK_SPC_PATH=missing, GTB_PLAYBACK_SPC_FRAME='-1')),
      ('suffix', dict(GTB_PLAYBACK_SPC_PATH=missing, GTB_PLAYBACK_SPC_FRAME='1x'))]:
    run(name, settings, False)
  if Path(missing).exists() or hashlib.sha256(args.rom.read_bytes()).digest() != before:
    raise AssertionError('Unexpected output or modified original ROM')
  for kind, suffix in (('wav', '.wav'), ('trace', '.csv')):
    for observer in ('SPC', 'APU_STATE'):
      name = 'alias-' + observer.lower() + '-' + kind
      settings = {'GTB_PLAYBACK_' + observer + '_PATH': str(args.out / (name + suffix))}
      if observer == 'SPC':
        settings['GTB_PLAYBACK_SPC_FRAME'] = '220'
      run(name, settings, False)
  name = 'alias-normalized'
  run(name, dict(GTB_PLAYBACK_SPC_PATH=os.path.join(str(args.out), '.', name + '.wav'),
      GTB_PLAYBACK_SPC_FRAME='220'), False)
  if os.name == 'nt':
    name = 'alias-case'
    run(name, dict(GTB_PLAYBACK_SPC_PATH=str(args.out / (name + '.wav')).upper(),
        GTB_PLAYBACK_SPC_FRAME='220'), False)
  name = 'alias-observers'
  same = str(args.out / 'shared-observer.spc')
  run(name, dict(GTB_PLAYBACK_SPC_PATH=same, GTB_PLAYBACK_SPC_FRAME='220',
      GTB_PLAYBACK_APU_STATE_PATH=same), False)
  if Path(same).exists() or hashlib.sha256(args.rom.read_bytes()).digest() != before:
    raise AssertionError('Collision control changed an original or created output')
  baseline = args.out / 'baseline.wav'
  baseline_hash = hashlib.sha256(baseline.read_bytes()).digest()
  unused = args.out / 'primary-must-not-exist.csv'
  for wav, trace in ((baseline, unused), (args.rom.resolve(), unused),
      (unused, unused)):
    controls += 1
    result = subprocess.run([str(args.exe.resolve()), str(args.rom.resolve()),
        str(wav), str(trace), '240', '255'], env=env, capture_output=True, timeout=90)
    if result.returncode == 0 or unused.exists():
      raise AssertionError('Invalid primary output accepted or created')
  if hashlib.sha256(baseline.read_bytes()).digest() != baseline_hash or \
      hashlib.sha256(args.rom.read_bytes()).digest() != before:
    raise AssertionError('Primary output guard changed existing PCM or ROM')
  print(f'PASS: {controls} controls; snapshot/state capture, exact playback invariance, '
      'bounded rows, no overwrite, normalized aliases, invalid controls, originals')


if __name__ == '__main__':
  main()
