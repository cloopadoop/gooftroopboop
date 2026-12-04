"""Private DSP observation controls; caller supplies ROM and existing empty output directory."""
import argparse
import csv
import hashlib
import json
import os
from pathlib import Path
import subprocess


def main():
  parser = argparse.ArgumentParser(description=__doc__)
  parser.add_argument('--exe', type=Path, required=True)
  parser.add_argument('--baseline-exe', type=Path, required=True)
  parser.add_argument('--rom', type=Path, required=True)
  parser.add_argument('--out', type=Path, required=True)
  args = parser.parse_args()
  if not args.out.is_dir() or any(args.out.iterdir()):
    raise ValueError('dsp-controls-require-existing-empty-output')
  inputs = [args.exe, args.baseline_exe, args.rom]
  digest = lambda p: hashlib.sha256(p.read_bytes()).hexdigest()
  before = [digest(p) for p in inputs]
  env = {k: v for k, v in os.environ.items() if not k.startswith('GTB_PLAYBACK_')}
  count = 0

  def run(name, settings, accepted, exe=None):
    nonlocal count
    count += 1
    wav, trace = [args.out / (name + suffix) for suffix in ('.wav', '.csv')]
    result = subprocess.run([str((exe or args.exe).resolve()), str(args.rom.resolve()),
        str(wav), str(trace), '240', '255'], env=dict(env, **settings),
        capture_output=True, timeout=90)
    if (result.returncode == 0) != accepted:
      raise ValueError('dsp-control-result-' + name)
    if not accepted and (wav.exists() or trace.exists()):
      raise ValueError('dsp-rejection-created-primary-output-' + name)
    return wav

  baseline = run('original', {}, True, args.baseline_exe)
  ordinary = run('diagnostic-off', {}, True)
  observed = args.out / 'dsp.csv'
  state = args.out / 'state.csv'
  clocks = args.out / 'dsp-clocks.csv'
  envelope = args.out / 'dsp-envelope.csv'
  effective = args.out / 'dsp-effective.csv'
  traced = run('diagnostic-on', dict(GTB_PLAYBACK_DSP_TRACE_PATH=str(observed),
      GTB_PLAYBACK_APU_STATE_PATH=str(state), GTB_PLAYBACK_DSP_CLOCK_PATH=str(clocks),
      GTB_PLAYBACK_DSP_ENVELOPE_PATH=str(envelope), GTB_PLAYBACK_DSP_EFFECTIVE_PATH=str(effective)), True)
  if not (digest(baseline) == digest(ordinary) == digest(traced)):
    raise ValueError('dsp-observation-changed-playback')
  with clocks.open() as stream:
    clock_reader = csv.DictReader(stream)
    if clock_reader.fieldnames != ['frame', 'reset_segment', 'dsp_clock', 'dsp_phase']:
      raise ValueError('dsp-clock-schema-invalid')
    clock_rows = [{key: int(value) for key, value in row.items()} for row in clock_reader]
  if len(clock_rows) != 240 or not any(row['dsp_clock'] for row in clock_rows):
    raise ValueError('dsp-clock-observation-missing')
  for index, row in enumerate(clock_rows):
    if row['frame'] != index or not 0 <= row['dsp_clock'] <= 100000000 or \
        not 0 <= row['reset_segment'] <= 10000 or row['dsp_phase'] != row['dsp_clock'] % 32:
      raise ValueError('dsp-clock-observation-invalid')
    if index and (row['reset_segment'] < clock_rows[index - 1]['reset_segment'] or
        (row['reset_segment'] == clock_rows[index - 1]['reset_segment'] and
          row['dsp_clock'] < clock_rows[index - 1]['dsp_clock'])):
      raise ValueError('dsp-clock-observation-order-invalid')
  with observed.open() as stream:
    rows = list(csv.DictReader(stream))
  fields = {'frame', 'host_cpu_cycle', 'relative_spc_clock', 'address', 'value',
      'reset_segment', 'absolute_spc_clock'}
  if not rows or len(rows) > 1000000:
    raise ValueError('dsp-trace-empty-or-unbounded')
  values = [{k: int(v) for k, v in row.items()} for row in rows]
  if any(set(row) != fields or not 0 <= row['frame'] < 240 or not 0 <= row['address'] <= 255
      or not 0 <= row['value'] <= 255 for row in values):
    raise ValueError('dsp-trace-schema-invalid')
  if any(b['frame'] < a['frame'] for a, b in zip(values, values[1:])):
    raise ValueError('dsp-trace-frame-order-invalid')
  if any(b['reset_segment'] < a['reset_segment'] or
      (a['reset_segment'] == b['reset_segment'] and b['absolute_spc_clock'] < a['absolute_spc_clock'])
      for a, b in zip(values, values[1:])):
    raise ValueError('dsp-trace-epoch-order-invalid')
  preserved = digest(observed)
  run('existing', dict(GTB_PLAYBACK_DSP_TRACE_PATH=str(observed)), False)
  run('empty', dict(GTB_PLAYBACK_DSP_TRACE_PATH=''), False)
  run('rom-alias', dict(GTB_PLAYBACK_DSP_TRACE_PATH=str(args.rom.resolve())), False)
  for label, suffix in [('wav', '.wav'), ('cpu-trace', '.csv')]:
    run('alias-' + label, dict(GTB_PLAYBACK_DSP_TRACE_PATH=str(args.out / ('alias-' + label + suffix))), False)
  shared = args.out / 'must-not-exist.csv'
  run('observer-alias', dict(GTB_PLAYBACK_DSP_TRACE_PATH=str(shared),
      GTB_PLAYBACK_APU_STATE_PATH=str(shared)), False)
  if shared.exists() or digest(observed) != preserved or before != [digest(p) for p in inputs]:
    raise ValueError('dsp-control-changed-existing-input-or-output')
  preserved_clocks = digest(clocks)
  with envelope.open() as stream:
    envelope_reader = csv.DictReader(stream)
    if envelope_reader.fieldnames != ['frame', 'reset_segment', 'dsp_clock', 'envx']:
      raise ValueError('dsp-envelope-header-invalid')
    envelope_rows = [{key: int(value) for key, value in row.items()} for row in envelope_reader]
  if not envelope_rows or len(envelope_rows) > 2000000:
    raise ValueError('dsp-envelope-observations-missing-or-unbounded')
  for index, row in enumerate(envelope_rows):
    if not 0 <= row['frame'] < 240 or not 0 <= row['envx'] <= 127 or \
        not 0 <= row['reset_segment'] <= 10000 or not 0 < row['dsp_clock'] <= 100000000 or \
        row['dsp_clock'] % 32 != 17:
      raise ValueError('dsp-envelope-observation-invalid')
    if index and (row['frame'] < envelope_rows[index - 1]['frame'] or
        row['reset_segment'] < envelope_rows[index - 1]['reset_segment'] or
        (row['reset_segment'] == envelope_rows[index - 1]['reset_segment'] and
          row['dsp_clock'] <= envelope_rows[index - 1]['dsp_clock'])):
      raise ValueError('dsp-envelope-observation-order-invalid')
  for name, target in [('existing', clocks), ('rom', args.rom.resolve()),
      ('wav', args.out / 'clock-wav.wav'), ('cpu', args.out / 'clock-cpu.csv')]:
    run('clock-' + name, dict(GTB_PLAYBACK_DSP_CLOCK_PATH=str(target)), False)
  run('clock-empty', dict(GTB_PLAYBACK_DSP_CLOCK_PATH=''), False)
  run('clock-observer-alias', dict(GTB_PLAYBACK_DSP_CLOCK_PATH=str(shared),
      GTB_PLAYBACK_APU_STATE_PATH=str(shared)), False)
  if shared.exists() or digest(clocks) != preserved_clocks or before != [digest(p) for p in inputs]:
    raise ValueError('dsp-clock-control-changed-existing-input-or-output')
  preserved_envelope = digest(envelope)
  for name, target in [('existing', envelope), ('rom', args.rom.resolve()),
      ('wav', args.out / 'envelope-wav.wav'), ('cpu', args.out / 'envelope-cpu.csv')]:
    run('envelope-' + name, dict(GTB_PLAYBACK_DSP_ENVELOPE_PATH=str(target)), False)
  run('envelope-empty', dict(GTB_PLAYBACK_DSP_ENVELOPE_PATH=''), False)
  run('envelope-observer-alias', dict(GTB_PLAYBACK_DSP_ENVELOPE_PATH=str(shared),
      GTB_PLAYBACK_DSP_CLOCK_PATH=str(shared)), False)
  if shared.exists() or digest(envelope) != preserved_envelope or before != [digest(p) for p in inputs]:
    raise ValueError('dsp-envelope-control-changed-existing-input-or-output')
  with effective.open() as stream:
    effective_reader = csv.DictReader(stream)
    if effective_reader.fieldnames != ['frame', 'reset_segment', 'dsp_clock', 'dsp_phase', 'address', 'value']:
      raise ValueError('dsp-effective-header-invalid')
    effective_rows = [{key: int(value) for key, value in row.items()} for row in effective_reader]
  if not effective_rows or len(effective_rows) > 1000000:
    raise ValueError('dsp-effective-observations-missing-or-unbounded')
  for index, row in enumerate(effective_rows):
    if not 0 <= row['frame'] < 240 or not 0 <= row['value'] <= 255 or \
        not 0 <= row['reset_segment'] <= 10000 or not 0 <= row['dsp_clock'] <= 100000000 or \
        row['dsp_phase'] != row['dsp_clock'] % 32 or \
        row['address'] not in {*range(0x40, 0x4a), 0x2d, 0x3d, 0x4c, 0x5c, 0x6c}:
      raise ValueError('dsp-effective-observation-invalid')
    if index and (row['frame'] < effective_rows[index - 1]['frame'] or
        row['reset_segment'] < effective_rows[index - 1]['reset_segment'] or
        (row['reset_segment'] == effective_rows[index - 1]['reset_segment'] and
          row['dsp_clock'] < effective_rows[index - 1]['dsp_clock'])):
      raise ValueError('dsp-effective-observation-order-invalid')
  preserved_effective = digest(effective)
  for name, target in [('existing', effective), ('rom', args.rom.resolve()),
      ('wav', args.out / 'effective-wav.wav'), ('cpu', args.out / 'effective-cpu.csv')]:
    run('effective-' + name, dict(GTB_PLAYBACK_DSP_EFFECTIVE_PATH=str(target)), False)
  run('effective-empty', dict(GTB_PLAYBACK_DSP_EFFECTIVE_PATH=''), False)
  run('effective-observer-alias', dict(GTB_PLAYBACK_DSP_EFFECTIVE_PATH=str(shared),
      GTB_PLAYBACK_DSP_ENVELOPE_PATH=str(shared)), False)
  if shared.exists() or digest(effective) != preserved_effective or before != [digest(p) for p in inputs]:
    raise ValueError('dsp-effective-control-changed-existing-input-or-output')
  report = dict(passed=True, controls=count, observed_writes=len(rows),
      playback_equal_with_original=True, observation_playback_invariant=True,
      inputs_unchanged=True, executable_sha256=before[0], baseline_executable_sha256=before[1],
      rom_sha256=before[2], trace_sha256=preserved,
      dsp_clock_sha256=preserved_clocks, dsp_clock_frames=len(clock_rows),
      dsp_phase_consistent=True,
      dsp_envelope_sha256=preserved_envelope, dsp_envelope_events=len(envelope_rows),
      dsp_effective_sha256=preserved_effective, dsp_effective_writes=len(effective_rows),
      scope='SPC writes and observed DSP progress at video-frame boundaries; not fidelity approval')
  (args.out / 'report.json').write_text(json.dumps(report, indent=2))
  print(json.dumps({k: report[k] for k in ('passed', 'controls', 'observed_writes',
      'playback_equal_with_original', 'observation_playback_invariant', 'inputs_unchanged')}))


if __name__ == '__main__':
  main()
