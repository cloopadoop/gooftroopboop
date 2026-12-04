"""Opt-in sampled-controller controls; requires a private ROM and empty output directory."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import subprocess

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('--rom', type=Path, required=True)
parser.add_argument('--out', type=Path, required=True)
args = parser.parse_args()
if not args.out.is_dir() or any(args.out.iterdir()):
    raise SystemExit('Output directory must already exist and be empty')
executable = Path(__file__).parent / 'build/Release/cpu_playback.exe'
original_hash = hashlib.sha256(args.rom.read_bytes()).hexdigest()
environment = {k: v for k, v in os.environ.items() if not k.startswith('GTB_PLAYBACK_')}
rows = []

def require(condition, rule):
    if not condition:
        raise AssertionError(rule)

cases = [('default', None, True), ('zero-pad', '0:600:0000', True),
         ('empty', '', False), ('trailing-comma', '1:2:1000,', False),
         ('empty-entry', '1:2:1000,,3:4:1000', False), ('missing-field', '1:2', False),
         ('extra-field', '1:2:1000:0', False), ('overlap', '1:4:1000,3:5:1000', False),
         ('reverse', '4:3:1000', False), ('zero-length', '3:3:1000', False),
         ('negative', '-1:2:1000', False), ('past-end', '599:601:1000', False),
         ('reserved-bits', '1:2:0001', False), ('large-mask', '1:2:10000', False),
         ('invalid-hex', '1:2:ZZZZ', False), ('overflow', '9' * 80 + ':90:1000', False),
         ('too-many', ','.join(f'{i}:{i+1}:0000' for i in range(65)), False),
         ('adjacent', '0:1:0000,1:2:0000', True)]
for name, schedule, valid in cases:
    wav, trace = args.out / (name + '.wav'), args.out / (name + '.csv')
    env = dict(environment)
    if schedule is not None: env['GTB_PLAYBACK_PAD1_FRAMES'] = schedule
    result = subprocess.run([str(executable), str(args.rom), str(wav), str(trace), '600', '255'],
                            env=env, capture_output=True, timeout=90,
                            creationflags=subprocess.CREATE_NO_WINDOW if os.name == 'nt' else 0)
    if valid:
        require(result.returncode == 0 and wav.is_file() and trace.is_file(), name)
    else:
        require(result.returncode != 0 and not wav.exists() and not trace.exists(), name)
    rows.append(dict(case=name, passed=True))
reference = (args.out / 'default.wav').read_bytes()
for name in ('zero-pad', 'adjacent'):
    require((args.out / (name + '.wav')).read_bytes() == reference, 'No-op input changed PCM')
require(hashlib.sha256(args.rom.read_bytes()).hexdigest() == original_hash, 'Source ROM changed')
(args.out / 'report.json').write_text(json.dumps(dict(passed=True, cases=rows,
    source_unchanged=True, no_op_pcm_equal=True), indent=2))
print(f'{len(rows)} controller controls passed; no-op schedules preserve PCM')
