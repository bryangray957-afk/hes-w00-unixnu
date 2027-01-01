# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Exercise real menu generation; replace image builders with an early capture."""
from contextlib import ExitStack, redirect_stdout
import importlib.util
import io
import json
from pathlib import Path
import sys
import tempfile
import tomllib
import unittest
from unittest.mock import patch

ROOT = Path(__file__).resolve().parents[1]
SPEC = importlib.util.spec_from_file_location('hes_ram_pack', ROOT / 'scripts/pack-m4-ram-chain.py')
PACK = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(PACK)


class CapturedMenu(Exception):
    pass


def generate_menu(*options):
    with tempfile.TemporaryDirectory() as folder, ExitStack() as stack:
        fixture = Path(folder) / 'fixture'
        fixture.write_bytes(b'menu test fixture only')
        captured = []

        def capture(_path, _size, text, _files):
            captured.append(text)
            raise CapturedMenu

        argv = ['pack', '--kernel', str(fixture), '--fd', str(fixture),
                '--out-dir', str(Path(folder) / 'out'),
                '--unique-chip-id', '0000000000000001', *options]
        stack.enter_context(patch.object(sys, 'argv', argv))
        stack.enter_context(patch.object(PACK, 'compile_dtb', return_value=fixture))
        stack.enter_context(patch.object(PACK, 'generate_adt', return_value=fixture))
        stack.enter_context(patch.object(PACK, 'prepare_raw_macho_kernel', return_value=fixture))
        stack.enter_context(patch.object(PACK, 'build_fat32_image', side_effect=capture))
        stack.enter_context(redirect_stdout(io.StringIO()))
        try:
            PACK.main()
        except CapturedMenu:
            pass
        if len(captured) != 1:
            raise AssertionError('Menu did not reach the image builder exactly once')
        return tomllib.loads(captured[0])


def config(default='xnu', args='', *, duplicate=False):
    text = '[boot]\ndefault = ' + json.dumps(default)
    text += '\n[[entry]]\nid = "xnu"\nargs = ' + json.dumps(args, ensure_ascii=False)
    if duplicate:
        text += '\n[[entry]]\nid = "xnu"'
    return text


class MenuTests(unittest.TestCase):
    def test_automatic_fan_is_separate_and_opt_in(self):
        baseline = generate_menu('--stage4c', '--daily-check')
        self.assertNotIn('xnu-fauto', [e['id'] for e in baseline['entry']])
        menu = generate_menu('--stage4c', '--daily-check', '--fan-auto')
        entry = next(e for e in menu['entry'] if e['id'] == 'xnu-fauto')
        self.assertEqual([e for e in menu['entry'] if e is not entry], baseline['entry'])
        self.assertEqual(menu['boot']['default'], baseline['boot']['default'])
        values = dict(t.split('=', 1) for t in entry['args'].split() if '=' in t)
        for key, value in {'hes-fan': '4', 'hes-power': '1', 'hes-usb-cdc': '2',
                           'hes-touch': '3', 'hes-touch-wake': '0'}.items():
            self.assertEqual(values[key], value)
        self.assertNotIn('hes-fan-test-pct', values)
        self.assertLessEqual(len(entry['args'].encode('ascii')), 1023)
        conflicts = PACK.fan_automatic_args('hes-fan-test-pct=100 hes-fan-ppr=1 '
            'hes-usb-host=3 hes-wifi=3 honorwifi=5 hes-bt=3 hes-pwr-sleep=2')
        values = dict(t.split('=', 1) for t in conflicts.split() if '=' in t)
        self.assertEqual(values['hes-fan-ppr'], '2')
        for key in ('hes-usb-host', 'hes-wifi', 'honorwifi', 'hes-bt', 'hes-pwr-sleep'):
            self.assertEqual(values[key], '0')
        for options in (['--kernel', 'missing', '--fan-auto'],
                        ['--adt-only', '--stage4c', '--fan-auto'],
                        ['--kernel', 'missing', '--stage4c', '--default-entry', 'xnu-fauto']):
            with self.subTest(options=options), patch.object(sys, 'argv', ['pack', *options]), \
                    patch.object(PACK, 'compile_dtb') as compile_dtb:
                with self.assertRaises(SystemExit):
                    PACK.main()
                compile_dtb.assert_not_called()

    def test_usb3_check_preserves_existing_entries(self):
        baseline = generate_menu('--stage4c', '--daily-check', '--fan-full-trial')
        menu = generate_menu('--stage4c', '--daily-check', '--fan-full-trial',
                             '--usb3-check', '--default-entry', 'xnu-u4')
        entry = next(e for e in menu['entry'] if e['id'] == 'xnu-u4')
        self.assertEqual([e for e in menu['entry'] if e is not entry], baseline['entry'])
        self.assertEqual(menu['boot']['default'], 'xnu-u4')
        values = dict(t.split('=', 1) for t in entry['args'].split() if '=' in t)
        for key, expected in {'hes-usb-ss': '1', 'hes-usb-host': '3', 'hes-usb-cdc': '0',
                              'hes-power': '3', 'hes-batt-ocv': '1',
                              'hes-pwr-sleep': '2', 'hes-touch': '3', 'hes-touch-wake': '0'}.items():
            self.assertEqual(values[key], expected)
        self.assertLessEqual(len(entry['args'].encode('ascii')), 1023)
        self.assertNotIn('hes-fan', values)
        self.assertNotIn('xnu-u4', [e['id'] for e in baseline['entry']])

    def test_usb3_requires_opt_in_and_is_neutralized_elsewhere(self):
        for options in (['--kernel', 'missing', '--usb3-check'],
                        ['--adt-only', '--stage4c', '--usb3-check'],
                        ['--kernel', 'missing', '--stage4c', '--default-entry', 'xnu-u4']):
            with self.subTest(options=options), patch.object(sys, 'argv', ['pack', *options]), \
                    patch.object(PACK, 'compile_dtb') as compile_dtb:
                with self.assertRaises(SystemExit):
                    PACK.main()
                compile_dtb.assert_not_called()
        for profile in (PACK.daily_check_args, PACK.fan_trial_args, PACK.fan_full_trial_args):
            self.assertIn('hes-usb-ss=0', profile('hes-usb-ss=1 hes-usb-ss=2').split())
        usb = PACK.usb3_check_args('hes-usb-ss=0 hes-usb-ss=2 hes-wifi=3 hes-bt=3')
        self.assertEqual(usb.split().count('hes-usb-ss=1'), 1)
        self.assertIn('hes-wifi=0', usb.split())
        self.assertIn('hes-bt=0', usb.split())

    def test_joint_entry_and_existing_entries(self):
        baseline = generate_menu('--stage4c')
        joint = generate_menu('--stage4c', '--daily-check', '--default-entry', 'xnu-daily-check')
        new_entry = next(e for e in joint['entry'] if e['id'] == 'xnu-daily-check')
        self.assertEqual([e for e in joint['entry'] if e is not new_entry], baseline['entry'])
        self.assertEqual(joint['boot']['default'], 'xnu-daily-check')
        self.assertNotIn('xnu-daily', [e['id'] for e in joint['entry']])
        args = dict(t.split('=', 1) for t in new_entry['args'].split() if '=' in t)
        for key, expected in {'hes-usb-cdc': '0', 'hes-usb-host': '3', 'hes-power': '3',
                              'hes-batt-ocv': '1', 'hes-pwr-sleep': '2', 'hes-touch': '3',
                              'hes-touch-wake': '0', 'hes-fan': '1'}.items():
            self.assertEqual(args[key], expected)
        self.assertNotIn('stderr-log', args)
        self.assertIn('Read-Only', new_entry['title'])
        self.assertLessEqual(len(new_entry['args'].encode('ascii')), 1023)

    def test_conflicting_experiments_are_neutralized(self):
        base = ('hes-usb-cdc=2 hes-usb-cdc=1 hes-usb-host=2 hes-power=1 hes-fan=2 '
                'hes-fan-test-pct=100 hes-wifi=3 hes-bt=3 hes-haptics=3 '
                'hes-audio-probe=1 hes-camera=3 hes-flash=1')
        result = PACK.daily_check_args(base).split()
        keys = [t.split('=', 1)[0] for t in result]
        self.assertEqual(len(keys), len(set(keys)))
        values = dict(t.split('=', 1) for t in result)
        for key in ('hes-fan-test-pct', 'hes-wifi', 'hes-bt', 'hes-haptics',
                    'hes-audio-probe', 'hes-camera', 'hes-flash'):
            self.assertEqual(values[key], '0')
        self.assertEqual(values['hes-fan'], '1')
        self.assertEqual(values['hes-usb-cdc'], '0')

    def test_storage_and_unknown_options_preserved(self):
        source = '-v baldur-root-partition=efisp data-persist=0 aks-keybag=1 custom=retained'
        result = PACK.daily_check_args(source).split()
        for token in source.split():
            self.assertIn(token, result)

    def test_honor_gauge_candidate_is_separate_from_joint_check(self):
        menu = generate_menu('--stage4c', '--default-entry', 'xnu-p3g')
        entry = next(e for e in menu['entry'] if e['id'] == 'xnu-p3g')
        args = dict(t.split('=', 1) for t in entry['args'].split() if '=' in t)
        self.assertEqual(args['hes-batt-oem'], '1')
        self.assertEqual(args['hes-batt-ocv'], '1')
        self.assertLessEqual(len(entry['args'].encode('ascii')), 1023)
        for profile in (PACK.daily_check_args, PACK.fan_trial_args, PACK.fan_full_trial_args):
            args = profile('hes-batt-oem=1').split()
            self.assertIn('hes-batt-oem=0', args)

    def test_all_stage_modes_generate_valid_defaults(self):
        for flags in ((), ('--stage4a',), ('--stage4b',), ('--stage4c',)):
            with self.subTest(flags=flags):
                menu = generate_menu(*flags)
                self.assertIn(menu['boot']['default'], [e['id'] for e in menu['entry']])

    def test_no_joint_entry_without_flag(self):
        menu = generate_menu('--stage4c')
        self.assertNotIn('xnu-daily-check', [e['id'] for e in menu['entry']])

    def test_missing_default_and_duplicate_ids_rejected(self):
        with self.assertRaisesRegex(SystemExit, 'not present'):
            PACK.validate_kernel_menu(config(default='missing'))
        with self.assertRaisesRegex(SystemExit, 'duplicate'):
            PACK.validate_kernel_menu(config(duplicate=True))
        with self.assertRaisesRegex(SystemExit, 'not present'):
            generate_menu('--stage4a', '--default-entry', 'xnu-f1')

    def test_command_line_byte_limit(self):
        self.assertEqual(PACK.validate_kernel_menu(config(args='x' * 1023)), (1, 'xnu', 1023))
        with self.assertRaisesRegex(SystemExit, '1024 B'):
            PACK.validate_kernel_menu(config(args='x' * 1024))
        with self.assertRaisesRegex(SystemExit, 'non-ASCII'):
            PACK.validate_kernel_menu(config(args='test=中'))
        with self.assertRaisesRegex(SystemExit, '> 1023'):
            generate_menu('--stage4c', '--daily-check', '--extra-args', 'extra=' + 'x' * 50)

    def test_joint_flag_requirements_before_build(self):
        for options in (['--kernel', 'missing', '--daily-check'],
                        ['--adt-only', '--stage4c', '--daily-check'],
                        ['--kernel', 'missing', '--stage4c', '--default-entry', 'xnu-daily-check']):
            with self.subTest(options=options), patch.object(sys, 'argv', ['pack', *options]), \
                    patch.object(PACK, 'compile_dtb') as compile_dtb:
                with self.assertRaises(SystemExit):
                    PACK.main()
                compile_dtb.assert_not_called()

    def test_fan_trial_entry_is_opt_in(self):
        baseline = generate_menu('--stage4c')
        self.assertNotIn('xnu-f3', [e['id'] for e in baseline['entry']])
        menu = generate_menu('--stage4c', '--fan-trial', '--default-entry', 'xnu-f3')
        entry = next(e for e in menu['entry'] if e['id'] == 'xnu-f3')
        self.assertEqual([e for e in menu['entry'] if e is not entry], baseline['entry'])
        values = dict(t.split('=', 1) for t in entry['args'].split() if '=' in t)
        for key, expected in {'hes-fan': '3', 'hes-fan-test-pct': '30', 'hes-power': '1',
                              'hes-usb-cdc': '2', 'hes-touch-wake': '0'}.items():
            self.assertEqual(values[key], expected)
        self.assertLessEqual(len(entry['args'].encode('ascii')), 1023)
        combined = generate_menu('--stage4c', '--fan-trial', '--daily-check')
        self.assertEqual(len(combined['entry']), len(baseline['entry']) + 2)
        self.assertEqual(combined['boot']['default'], baseline['boot']['default'])

    def test_fan_trial_neutralizes_other_experiments(self):
        source = ('-v data-persist=0 custom=retained hes-usb-host=3 hes-pwr-sleep=2 '
                  'hes-batt-ocv=1 hes-fan-test-pct=100 hes-fan-test-pct=20 hes-fan-ppr=1 '
                  'hes-wifi=3 hes-bt=3 hes-camera=3 hes-flash=1 hes-haptics=3 hes-audio-probe=1')
        result = PACK.fan_trial_args(source).split()
        values = dict(t.split('=', 1) for t in result if '=' in t)
        self.assertEqual(sum(t.startswith('hes-fan-test-pct=') for t in result), 1)
        self.assertEqual(values['hes-fan-test-pct'], '30')
        self.assertEqual(values['hes-fan-ppr'], '2')
        for key in ('hes-usb-host', 'hes-pwr-sleep', 'hes-batt-ocv', 'hes-wifi', 'hes-bt',
                    'hes-camera', 'hes-flash', 'hes-haptics', 'hes-audio-probe'):
            self.assertEqual(values[key], '0')
        self.assertIn('data-persist=0', result)
        self.assertIn('custom=retained', result)
        full = PACK.fan_full_trial_args(source).split()
        self.assertEqual(full, ['hes-fan-test-pct=100' if t == 'hes-fan-test-pct=30' else t for t in result])

    def test_full_fan_trial_requires_separate_opt_in(self):
        baseline = generate_menu('--stage4c', '--fan-trial', '--daily-check')
        self.assertNotIn('xnu-f4', [e['id'] for e in baseline['entry']])
        menu = generate_menu('--stage4c', '--fan-trial', '--fan-full-trial', '--daily-check',
                             '--default-entry', 'xnu-f4')
        full = next(e for e in menu['entry'] if e['id'] == 'xnu-f4')
        low = next(e for e in menu['entry'] if e['id'] == 'xnu-f3')
        self.assertEqual([e for e in menu['entry'] if e is not full], baseline['entry'])
        self.assertEqual(menu['boot']['default'], 'xnu-f4')
        self.assertIn('hes-fan-test-pct=30', low['args'].split())
        self.assertIn('hes-fan-test-pct=100', full['args'].split())
        self.assertEqual(full['args'].split(),
                         ['hes-fan-test-pct=100' if t == 'hes-fan-test-pct=30' else t for t in low['args'].split()])
        self.assertLessEqual(len(full['args'].encode('ascii')), 1023)
        with self.assertRaisesRegex(SystemExit, '> 1023'):
            generate_menu('--stage4c', '--fan-full-trial', '--extra-args', 'extra=' + 'x' * 60)

    def test_fan_trial_requirements_before_build(self):
        for options in (['--kernel', 'missing', '--fan-trial'],
                        ['--adt-only', '--stage4c', '--fan-trial'],
                        ['--kernel', 'missing', '--stage4c', '--default-entry', 'xnu-f3'],
                        ['--kernel', 'missing', '--fan-full-trial'],
                        ['--adt-only', '--stage4c', '--fan-full-trial'],
                        ['--kernel', 'missing', '--stage4c', '--default-entry', 'xnu-f4'],
                        ['--kernel', 'missing', '--stage4c', '--fan-trial', '--default-entry', 'xnu-f4']):
            with self.subTest(options=options), patch.object(sys, 'argv', ['pack', *options]), \
                    patch.object(PACK, 'compile_dtb') as compile_dtb:
                with self.assertRaises(SystemExit):
                    PACK.main()
                compile_dtb.assert_not_called()


if __name__ == '__main__':
    unittest.main()
