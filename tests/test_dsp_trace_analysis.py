"""Synthetic controls for write timing analysis; no game fixtures or output directories."""
import copy
import io
from pathlib import Path
import sys
import unittest
from unittest.mock import patch

sys.path.insert(0, str(Path(__file__).parent / 'emulator'))
from dsp_trace_analysis import compare, compare_envelope_events, read_trace, FIELDS


def event(clock, address=0x45, value=1, frame=1, segment=2):
  return dict(frame=frame, host_cpu_cycle=clock, relative_spc_clock=clock,
      address=address, value=value, reset_segment=segment, absolute_spc_clock=clock)


def fixture():
  return [event(10), event(31, 0x4c, 16), event(50, 0x47, 3)]


class DspTraceAnalysis(unittest.TestCase):
  def test_bin_crossing_is_observation_not_fidelity(self):
    actual, control = fixture(), fixture()
    actual[1]['absolute_spc_clock'] = 33
    before = copy.deepcopy((actual, control))
    result = compare(actual, control, 4, 0, 3)
    self.assertEqual(result['keyon_absolute_spc_clock_deltas'], [2])
    self.assertEqual(result['keyon_32_clock_bin_difference_count'], 1)
    self.assertFalse(result['full_fidelity_passed'])
    self.assertFalse(result['causal_link_to_envx_established'])
    self.assertEqual((actual, control), before)

  def test_equal_data_does_not_approve_fidelity(self):
    result = compare(fixture(), fixture(), 4, 0, 3)
    self.assertTrue(result['ordered_voice_values_and_video_frames_equal'])
    self.assertEqual(result['keyon_absolute_spc_clock_deltas'], [0])
    self.assertFalse(result['full_fidelity_passed'])

  def test_extra_write_is_not_hidden_by_zip(self):
    actual = fixture() + [event(60)]
    result = compare(actual, fixture(), 4, 0, 3)
    self.assertEqual(result['voice_write_counts'], [3, 2])
    self.assertFalse(result['ordered_voice_values_and_video_frames_equal'])

  def test_changed_voice_value_remains_visible(self):
    actual = fixture()
    actual[0]['value'] = 2
    self.assertFalse(compare(actual, fixture(), 4, 0, 3)['ordered_voice_values_and_video_frames_equal'])

  def test_global_registers_are_not_voice_configuration(self):
    actual = fixture() + [event(60, 0x4d, 1), event(61, 0x4f, 2), event(62, 0x5c, 255)]
    result = compare(actual, fixture(), 4, 0, 3)
    self.assertEqual(result['voice_write_counts'], [2, 2])
    self.assertTrue(result['ordered_voice_values_and_video_frames_equal'])

  def test_other_voice_keyons_are_not_counted(self):
    actual = fixture() + [event(60, 0x4c, 4)]
    self.assertEqual(compare(actual, fixture(), 4, 0, 3)['keyon_counts'], [1, 1])

  def test_missing_keyon_is_not_aligned_by_zip(self):
    actual = fixture() + [event(60, 0x4c, 16)]
    result = compare(actual, fixture(), 4, 0, 3)
    self.assertEqual(result['keyon_counts'], [2, 1])
    self.assertFalse(result['paired_keyon_frames_and_reset_segments_equal'])
    self.assertEqual(result['keyon_absolute_spc_clock_deltas'], [])
    self.assertIsNone(result['keyon_32_clock_bin_difference_count'])

  def test_reset_segments_are_not_compared_as_one_epoch(self):
    actual = fixture()
    for row in actual:
      row['reset_segment'] = 3
    result = compare(actual, fixture(), 4, 0, 3)
    self.assertFalse(result['paired_keyon_frames_and_reset_segments_equal'])
    self.assertEqual(result['keyon_absolute_spc_clock_deltas'], [])

  def test_invalid_rows_reject_on_both_sides(self):
    mutations = [lambda r: r[0].pop('value'), lambda r: r[0].update(extra=0),
        lambda r: r[0].update(value=True), lambda r: r[0].update(value=-1),
        lambda r: r[0].update(value=256), lambda r: r[0].update(address=256),
        lambda r: r[0].update(reset_segment=-1), lambda r: r[0].update(frame=3600),
        lambda r: r[1].update(frame=0), lambda r: r[1].update(reset_segment=1),
        lambda r: r[1].update(absolute_spc_clock=9)]
    for side in (0, 1):
      for mutate in mutations:
        streams = [fixture(), fixture()]
        mutate(streams[side])
        with self.subTest(side=side), self.assertRaises(ValueError):
          compare(*streams, 4, 0, 3)

  def test_bounds_and_inactive_windows_reject(self):
    for voice, start, stop in [(True, 0, 3), (8, 0, 3), (4, -1, 3), (4, 3, 3), (4, 0, 3601)]:
      with self.subTest(voice=voice, start=start, stop=stop), self.assertRaises(ValueError):
        compare(fixture(), fixture(), voice, start, stop)
    for a, b in [([], fixture()), (fixture(), []), ([event(10)], fixture())]:
      with self.assertRaises(ValueError):
        compare(a, b, 4, 0, 3)

  def test_row_guard_works_without_assert_statements(self):
    with patch('dsp_trace_analysis.MAX_ROWS', 2), self.assertRaisesRegex(ValueError, 'row-limit'):
      compare(fixture(), fixture(), 4, 0, 3)

  def test_csv_rejections_do_not_echo_bad_values(self):
    header = ','.join(sorted(FIELDS))
    for text in [header + ',value\n', header + '\nnot-a-number\n',
        header + '\n' + ','.join(['not-a-number'] * len(FIELDS)) + '\n']:
      with patch.object(Path, 'stat') as stat, patch.object(Path, 'open', return_value=io.StringIO(text)):
        stat.return_value.st_size = len(text)
        with self.assertRaises(ValueError) as caught:
          list(read_trace(Path('synthetic.csv')))
        self.assertNotIn('not-a-number', str(caught.exception))

  def test_byte_guard_rejects_before_open(self):
    with patch.object(Path, 'stat') as stat, patch.object(Path, 'open') as opened:
      stat.return_value.st_size = 64 * 1024 * 1024 + 1
      with self.assertRaisesRegex(ValueError, 'byte-limit'):
        list(read_trace(Path('synthetic.csv')))
      opened.assert_not_called()


class EnvelopeEvents(unittest.TestCase):
  @staticmethod
  def sample(clock, value, segment=1, frame=1):
    return dict(frame=frame, reset_segment=segment, dsp_clock=clock, envx=value)

  def test_equal_sparse_representation_and_dense_representation_agree(self):
    a = [self.sample(17, 10), self.sample(81, 9)]
    b = [self.sample(17, 10), self.sample(49, 10), self.sample(81, 9)]
    original = copy.deepcopy((a, b))
    result = compare_envelope_events(a, b, 1, 17, 114)
    self.assertTrue(result['equal_time_envelopes_equal'])
    self.assertEqual(result['sample_count'], 4)
    self.assertFalse(result['full_fidelity_passed'])
    self.assertEqual((a, b), original)

  def test_one_sample_delay_remains_a_real_difference(self):
    a = [self.sample(17, 10), self.sample(49, 9)]
    b = [self.sample(17, 10), self.sample(81, 9)]
    result = compare_envelope_events(a, b, 1, 17, 113)
    self.assertEqual(result['differing_sample_count'], 1)
    self.assertEqual(result['first_difference_clock'], 49)
    self.assertEqual(result['longest_difference_clock_window'], [49, 81])
    self.assertEqual(result['maximum_envx_difference'], 1)
    self.assertFalse(result['equal_time_envelopes_equal'])

  def test_previous_value_is_carried_into_requested_window(self):
    a = [self.sample(17, 10), self.sample(113, 9)]
    b = [self.sample(17, 9)]
    result = compare_envelope_events(a, b, 1, 50, 145)
    self.assertEqual(result['sample_count'], 2)
    self.assertEqual(result['differing_sample_count'], 1)

  def test_distinct_difference_runs_remain_distinct(self):
    a = [self.sample(17, 1), self.sample(49, 0), self.sample(81, 1), self.sample(113, 0)]
    b = [self.sample(17, 0)]
    result = compare_envelope_events(a, b, 1, 17, 145)
    self.assertEqual(result['difference_runs'], 2)
    self.assertEqual(result['longest_difference_run_samples'], 1)

  def test_missing_segment_or_initial_value_rejects(self):
    for rows in ([], [self.sample(17, 0, segment=2)], [self.sample(49, 0)]):
      with self.subTest(rows=rows), self.assertRaises(ValueError):
        compare_envelope_events(rows, [self.sample(17, 0)], 1, 17, 100)

  def test_bad_schema_ranges_and_phases_reject(self):
    for key, value in [('frame', -1), ('frame', 3600), ('dsp_clock', 18),
        ('dsp_clock', -15), ('envx', 128), ('envx', True), ('reset_segment', -1)]:
      row = self.sample(17, 0)
      row[key] = value
      with self.subTest(key=key, value=value), self.assertRaises(ValueError):
        compare_envelope_events([row], [self.sample(17, 0)], 1, 17, 100)
    with self.assertRaises(ValueError):
      compare_envelope_events([dict(self.sample(17, 0), extra=1)], [self.sample(17, 0)], 1, 17, 100)

  def test_duplicate_and_reversed_clocks_reject(self):
    for clocks in ((17, 17), (49, 17)):
      with self.subTest(clocks=clocks), self.assertRaises(ValueError):
        compare_envelope_events([self.sample(c, 0) for c in clocks], [self.sample(17, 0)], 1, 17, 100)

  def test_reset_segment_changes_are_not_silently_paired(self):
    a = [self.sample(17, 0, segment=1), self.sample(17, 1, segment=2)]
    b = [self.sample(17, 0, segment=1)]
    with self.assertRaises(ValueError):
      compare_envelope_events(a, b, 2, 17, 100)

  def test_invalid_or_empty_windows_reject(self):
    for segment, start, stop in [(True, 17, 100), (1, 18, 20), (1, 30, 20), (1, 0, 100000001)]:
      with self.subTest(window=(segment, start, stop)), self.assertRaises(ValueError):
        compare_envelope_events([self.sample(17, 0)], [self.sample(17, 0)], segment, start, stop)


if __name__ == '__main__':
  unittest.main()
