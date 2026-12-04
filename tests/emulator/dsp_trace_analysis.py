"""Bounded DSP write comparison. A timing observation never approves audio fidelity."""
import argparse
import csv
import hashlib
import json
from pathlib import Path

FIELDS = {'frame', 'host_cpu_cycle', 'relative_spc_clock', 'address', 'value',
    'reset_segment', 'absolute_spc_clock'}
MAX_ROWS = 1000000
MAX_BYTES = 64 * 1024 * 1024


def compare_envelope_events(actual, control, segment, start, stop):
  """Compare sparse voice4 ENVX transitions sampled after DSP phase16.

  Caller must establish that the selected reset segments correspond. This does
  not compare PCM, other voices, driver ownership, or approve audible fidelity.
  """
  if any(type(value) is not int for value in (segment, start, stop)) or \
      not 0 <= segment <= 10000 or not 0 <= start < stop <= 100000000:
    raise ValueError('invalid-envelope-comparison-window')
  first = start + (17 - start) % 32
  if first >= stop:
    raise ValueError('empty-envelope-comparison-window')

  def validate(rows):
    selected, previous = [], None
    for index, row in enumerate(rows):
      if index >= 2000000 or set(row) != {'frame', 'reset_segment', 'dsp_clock', 'envx'} or \
          any(type(value) is not int for value in row.values()):
        raise ValueError('invalid-envelope-event-schema-or-limit')
      if not 0 <= row['frame'] < 3600 or not 0 <= row['reset_segment'] <= 10000 or \
          not 0 < row['dsp_clock'] <= 100000000 or row['dsp_clock'] % 32 != 17 or not 0 <= row['envx'] <= 127:
        raise ValueError('invalid-envelope-event-range-or-phase')
      if previous and (row['frame'] < previous['frame'] or row['reset_segment'] < previous['reset_segment'] or
          (row['reset_segment'] == previous['reset_segment'] and row['dsp_clock'] <= previous['dsp_clock'])):
        raise ValueError('nonmonotonic-envelope-events')
      previous = row
      if row['reset_segment'] == segment:
        selected.append(row)
    if not selected or selected[0]['dsp_clock'] > first:
      raise ValueError('missing-envelope-initial-value')
    return selected

  a, b = validate(actual), validate(control)
  ai, bi = 0, 0
  differences = 0
  maximum = 0
  run = longest = runs = 0
  first_difference = None
  longest_window = None
  for clock in range(first, stop, 32):
    while ai + 1 < len(a) and a[ai + 1]['dsp_clock'] <= clock:
      ai += 1
    while bi + 1 < len(b) and b[bi + 1]['dsp_clock'] <= clock:
      bi += 1
    delta = abs(a[ai]['envx'] - b[bi]['envx'])
    maximum = max(maximum, delta)
    if delta:
      differences += 1
      if not run:
        runs += 1
      run += 1
      if run > longest:
        longest = run
        longest_window = [clock - (run - 1) * 32, clock + 32]
      if first_difference is None:
        first_difference = clock
    else:
      run = 0
  return dict(voice=4, reset_segment=segment, comparison_clock_window=[start, stop],
      observed_phase=16, sample_count=len(range(first, stop, 32)),
      differing_sample_count=differences, maximum_envx_difference=maximum,
      difference_runs=runs, longest_difference_run_samples=longest,
      longest_difference_clock_window=longest_window,
      first_difference_clock=first_difference, equal_time_envelopes_equal=differences == 0,
      full_fidelity_passed=False, causal_link_established=False)


def read_trace(path):
  path = Path(path)
  if path.stat().st_size > MAX_BYTES:
    raise ValueError('dsp-trace-byte-limit')
  with path.open(newline='', encoding='utf-8') as stream:
    reader = csv.DictReader(stream)
    if reader.fieldnames is None or len(reader.fieldnames) != len(FIELDS) or set(reader.fieldnames) != FIELDS:
      raise ValueError('invalid-dsp-trace-header')
    for index, row in enumerate(reader):
      if index >= MAX_ROWS:
        raise ValueError('dsp-trace-row-limit')
      if set(row) != FIELDS or any(value is None for value in row.values()):
        raise ValueError('invalid-dsp-trace-row')
      try:
        yield {key: int(value) for key, value in row.items()}
      except (TypeError, ValueError):
        raise ValueError('invalid-dsp-trace-number') from None


def compare(actual, control, voice, start, stop):
  if type(voice) is not int or not 0 <= voice < 8:
    raise ValueError('invalid-dsp-trace-voice')
  if type(start) is not int or type(stop) is not int or not 0 <= start < stop <= 3600:
    raise ValueError('invalid-dsp-trace-window')

  def select(rows):
    writes, keyons = [], []
    previous = None
    count = 0
    for row in rows:
      count += 1
      if count > MAX_ROWS:
        raise ValueError('dsp-trace-row-limit')
      if set(row) != FIELDS or any(type(value) is not int for value in row.values()):
        raise ValueError('invalid-dsp-trace-schema')
      if not 0 <= row['frame'] < 3600 or not 0 <= row['address'] <= 255 or \
          not 0 <= row['value'] <= 255 or row['reset_segment'] < 0 or row['absolute_spc_clock'] < 0:
        raise ValueError('invalid-dsp-trace-range')
      if previous is not None and (row['frame'] < previous['frame'] or
          row['reset_segment'] < previous['reset_segment'] or
          (row['reset_segment'] == previous['reset_segment'] and
              row['absolute_spc_clock'] < previous['absolute_spc_clock'])):
        raise ValueError('nonmonotonic-dsp-trace')
      previous = row
      if start <= row['frame'] < stop:
        # Offsets C..F are global DSP registers, not this voice's registers.
        if voice * 16 <= row['address'] <= voice * 16 + 9:
          writes.append((row['frame'], row['address'], row['value']))
        if row['address'] == 0x4c and row['value'] & (1 << voice):
          keyons.append((row['frame'], row['reset_segment'], row['absolute_spc_clock']))
    if not count or not writes or not keyons:
      raise ValueError('inactive-dsp-trace-window')
    return writes, keyons, count

  a, ak, ac = select(actual)
  b, bk, bc = select(control)
  comparable = len(ak) == len(bk) and all(x[:2] == y[:2] for x, y in zip(ak, bk))
  deltas = [x[2] - y[2] for x, y in zip(ak, bk)] if comparable else []
  return dict(scope='Bounded write clocks; not DSP output phase, audible impact or root-cause approval',
      comparison_window=[start, stop - 1], voice=voice, input_row_counts=[ac, bc],
      voice_write_counts=[len(a), len(b)], ordered_voice_values_and_video_frames_equal=a == b,
      keyon_counts=[len(ak), len(bk)], paired_keyon_frames_and_reset_segments_equal=comparable,
      keyon_absolute_spc_clock_deltas=deltas,
      keyon_32_clock_bin_difference_count=(sum(x[2] // 32 != y[2] // 32 for x, y in zip(ak, bk))
          if comparable else None), dsp_output_phase_measured=False,
      causal_link_to_envx_established=False, full_fidelity_passed=False, gate_changed=False)


def main():
  parser = argparse.ArgumentParser(description=__doc__)
  parser.add_argument('--actual', type=Path, required=True)
  parser.add_argument('--control', type=Path, required=True)
  parser.add_argument('--voice', type=int, required=True)
  parser.add_argument('--start', type=int, required=True)
  parser.add_argument('--stop', type=int, required=True)
  args = parser.parse_args()
  paths = [args.actual, args.control]
  if any(path.stat().st_size > MAX_BYTES for path in paths):
    raise ValueError('dsp-trace-byte-limit')
  digest = lambda path: hashlib.sha256(path.read_bytes()).hexdigest()
  before = [digest(path) for path in paths]
  result = compare(read_trace(args.actual), read_trace(args.control), args.voice, args.start, args.stop)
  if before != [digest(path) for path in paths]:
    raise ValueError('dsp-trace-input-changed')
  result.update(input_sha256=before, inputs_unchanged=True)
  print(json.dumps(result))


if __name__ == '__main__':
  try:
    main()
  except (OSError, UnicodeError, ValueError):
    raise SystemExit('dsp-trace-analysis-rejected') from None
