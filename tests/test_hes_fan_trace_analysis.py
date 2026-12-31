# SPDX-License-Identifier: BSD-2-Clause-Patent
import importlib.util
from pathlib import Path
import unittest

ROOT = Path(__file__).resolve().parents[1]
SPEC = importlib.util.spec_from_file_location('fan_trace', ROOT / 'scripts/analyze-hes-fan-trace.py')
TRACE = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(TRACE)
CAPTURE = (ROOT / 'analysis/live-adb/root_fan_write_trial_authorized_20270101_042500.txt').read_text(encoding='utf-8')


class FanTraceTests(unittest.TestCase):
    def reject_change(self, old, new):
        self.assertIn(old, CAPTURE)
        with self.assertRaises(ValueError):
            TRACE.analyze(CAPTURE.replace(old, new, 1))

    def test_real_authorized_capture(self):
        result = TRACE.analyze(CAPTURE)
        self.assertTrue(result['restored_off'])
        self.assertEqual(result['trace_events'], 278)
        self.assertEqual(result['pwm_enabled_interval_seconds'], '5.607740')
        self.assertEqual([a['hardware_transfers'] for a in result['applies']], [24, 8, 20])
        self.assertIsNone(result['measured_rpm'])
        self.assertFalse(result['bulk_payload_bytes_observed'])
        self.assertFalse(result['macos_active_validated'])

    def test_preflight_and_missing_restoration(self):
        preflight = ROOT / 'analysis/live-adb/root_fan_write_trial_preflight_20270101_042358.txt'
        with self.assertRaises(ValueError):
            TRACE.analyze(preflight.read_text(encoding='utf-8'))
        for marker in ('[RESTORED_TARGET_PWM_ENABLE_ZERO]', '[CLEANUP_TARGET_ZERO_RC=0]',
                       '[TRACE_INSTANCE_REMOVE_RC=0]', 'TRIAL_SHELL_EXIT=0'):
            with self.subTest(marker=marker):
                self.reject_change(marker, marker + '_FAILED' if marker[0] != '[' else '')
        self.reject_change('[trial instance remaining]\nnone', '[trial instance remaining]\nhesfan')
        self.reject_change('[stderr]\n', '[stderr]\nerror\n')

    def test_loss_and_incomplete_buffer_stats(self):
        for key in ('overrun', 'commit overrun', 'dropped events', 'read events'):
            with self.subTest(key=key):
                self.reject_change('\n' + key + ': 0', '\n' + key + ': 1')
        self.reject_change('278/278', '277/278')
        self.reject_change('entries: 143', 'entries: 142')
        self.reject_change('dropped events: 0\n', '')

    def test_snapshot_mismatch_or_missing_fields(self):
        for old, new in [('eb46: 80', 'eb46: 00'), ('9044: 82', '9044: 02'),
                         ('9244: 80', '9244: 00'), ('9142: 00', '9142: 04'),
                         ('eb44: 12', 'eb44: 13'), ('eb45: 00\n', ''),
                         ('fan_speed_pwm=29', 'fan_speed_pwm=30')]:
            with self.subTest(old=old):
                self.reject_change(old, new)

    def test_wrong_write_values_order_and_bulk_size(self):
        for old, new in [('reg=eb46 val=a4', 'reg=eb46 val=80'),
                         ('reg=eb46 val=24', 'reg=eb46 val=0'),
                         ('reg=eb43 val=20', 'reg=eb43 val=0'),
                         ('reg=924a val=0', 'reg=924a val=1'),
                         ('reg=eb44 count=2', 'reg=eb44 count=1'),
                         ('reg=9241 count=1', 'reg=9041 count=1')]:
            with self.subTest(old=old):
                self.reject_change(old, new)

    def test_pwm_errors_channel_and_trial_bounds(self):
        for old, new in [('enabled=1 err=0', 'enabled=1 err=-5'),
                         ('pwmchip1.3:', 'pwmchip1.2:'),
                         ('duty_cycle=11600', 'duty_cycle=12000'),
                         ('2482.562815:', '2484.562815:'),
                         ('target=7000 duration_seconds=5', 'target=13000 duration_seconds=5')]:
            with self.subTest(old=old):
                self.reject_change(old, new)

    def test_reject_extra_writes_with_adjusted_counts(self):
        # Keep buffer counts consistent so semantic validation catches the write.
        text = CAPTURE.replace('278/278', '279/279').replace('entries: 143', 'entries: 144')
        extra = '          printf-15055   [005] d..1.  2482.956000: regmap_reg_write: 0-01 reg=eb46 val=a4\n'
        text = text.replace('[FILTERED_TRACE_END]', extra + '[FILTERED_TRACE_END]')
        with self.assertRaises(ValueError):
            TRACE.analyze(text)


if __name__ == '__main__':
    unittest.main()
