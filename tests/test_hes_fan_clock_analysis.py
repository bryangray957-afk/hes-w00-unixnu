# SPDX-License-Identifier: BSD-2-Clause-Patent
import copy
from fractions import Fraction
import importlib.util
from pathlib import Path
import unittest

ROOT = Path(__file__).resolve().parents[1]
SPEC = importlib.util.spec_from_file_location('fan_clock', ROOT / 'scripts/analyze-hes-fan-clock.py')
FAN = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(FAN)


def capture():
    message = ('HES POWER: fan-census PWM b0:0x1eb apid=519 owner=0 type=13 sub=0b '
               'st=01 r40=00 04 00 00 00 00 00 00 rc=0/0/0')
    return {'commit': 'synthetic-test', 'pwm_snapshots': [{'message': message} for _ in range(3)]}


class FanClockTests(unittest.TestCase):
    def test_disabled_readback_is_not_a_frequency(self):
        evidence = capture()
        original = copy.deepcopy(evidence)
        report = FAN.analyze(evidence)
        self.assertEqual(evidence, original)
        self.assertIsNone(report['observed']['configured_period_ns'])
        self.assertIsNone(report['observed']['measured_frequency_hz'])
        self.assertTrue(report['observed']['output_enable_register_zero'])
        self.assertFalse(report['active_output_authorized'])

    def test_twenty_five_khz_depends_on_counter_model(self):
        clock = FAN.decode_clock(0x03, 0x22)
        self.assertEqual(FAN.period_ns(clock, 'power_of_two'), 40000)
        self.assertEqual(FAN.period_ns(clock, 'counter_max'), 39375)
        self.assertEqual(Fraction(10**9, 39375), Fraction(1600000, 63))
        for model in FAN.MODELS:
            best = FAN.candidates(40000, model)[0]
            self.assertEqual((best['r41'], best['r42']), ('03', '22'))
            self.assertEqual(best['exact_target'], model == 'power_of_two')

    def test_all_clock_encodings_and_both_models(self):
        count = 0
        for bits in (6, 9):
            for selector in range(1, 4):
                for div, factor in enumerate((1, 3, 5, 6)):
                    for exponent in range(8):
                        clock = FAN.decode_clock((4 if bits == 9 else 0) | selector, (div << 5) | exponent)
                        self.assertEqual((clock['bits'], clock['prediv'], clock['exponent']), (bits, factor, exponent))
                        full = FAN.period_ns(clock, 'power_of_two')
                        maximum = FAN.period_ns(clock, 'counter_max')
                        self.assertGreater(full, maximum)
                        self.assertEqual(full / maximum, Fraction(1 << bits, (1 << bits) - 1))
                        count += 1
        self.assertEqual(count, 192)

    def test_reserved_fields_and_invalid_inputs(self):
        for r41, r42 in ((0x13, 0), (4, 8), (4, 0x10), (4, 0x80), (256, 0), (-1, 0), (True, 0)):
            with self.subTest(r41=r41, r42=r42), self.assertRaises(ValueError):
                FAN.decode_clock(r41, r42)
        for target in (0, -1, True):
            with self.assertRaises(ValueError):
                FAN.candidates(target, 'power_of_two')
        with self.assertRaises(ValueError):
            FAN.candidates(40000, 'unidentified')

    def test_reject_incomplete_failed_or_mismatched_capture(self):
        for before, after in (('type=13', 'type=0b'), ('rc=0/0/0', 'rc=0/-5/0'),
                              ('r40=00 04', 'r40=ff 04'), ('r40=00 04', 'r40=04')):
            evidence = capture()
            evidence['pwm_snapshots'][1]['message'] = evidence['pwm_snapshots'][1]['message'].replace(before, after)
            with self.subTest(change=after), self.assertRaises(ValueError):
                FAN.analyze(evidence)
        evidence = capture()
        evidence['pwm_snapshots'].pop()
        with self.assertRaises(ValueError):
            FAN.analyze(evidence)


if __name__ == '__main__':
    unittest.main()
