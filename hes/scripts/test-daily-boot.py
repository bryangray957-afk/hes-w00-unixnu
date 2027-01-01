"""Exercise one-use Fastboot location and write guards without device access."""
import hashlib
import json
from pathlib import Path
import tempfile
from types import SimpleNamespace
from unittest.mock import patch

import hes_daily_boot as boot


def exercise(case):
    direct, hub = 0x100000, 0x110000
    digest = lambda b: hashlib.sha256(b).hexdigest()
    with tempfile.TemporaryDirectory() as root:
        folder = Path(root)
        target = folder / 'pair'
        original = json.dumps(dict(port=direct, serial_sha256=digest(b'fixture')))
        target.write_text(original)
        image = folder / 'boot.img'
        image.write_bytes(b'ANDROID!fixture')
        writes = []
        bad_post = case in ('post-move', 'no-retries', 'post-timeout', 'write-timeout')
        stalled = case in ('reattach', 'replaced', 'still-stalled', 'no-return', 'disabled')
        success = case in ('ok', 'reattach')
        resets = []
        queries = []

        def recover(entry, port):
            assert (entry, port) == (10, hub) and not writes and not resets
            assert not (folder / 'flash-started').exists()
            resets.append(entry)

        def snapshot():
            port = direct if case == 'moved' or (writes and case == 'post-move') else hub
            vid, pid = (0x1209, 1) if case == 'guest' else (0x18d1, 0xd00d)
            return [{'locationID': port, 'idVendor': vid, 'idProduct': pid,
                     'USB Serial Number': 'fixture',
                     'IORegistryEntryID': 11 if resets and case != 'no-return' else 10}]

        def execute(argv, **kwargs):
            if argv[1] == 'devices':
                wrong = case == 'wrong' or (resets and case == 'replaced')
                out = ('other' if wrong else 'fixture') + ' fastboot\n'
                if case == 'two':
                    out += 'other fastboot\n'
            elif argv[3] == 'getvar':
                queries.append(argv[4])
                if argv[4] == 'current-slot' and (
                        (stalled and not resets) or case == 'still-stalled'
                        or (writes and case == 'post-timeout')):
                    raise boot.subprocess.TimeoutExpired(argv, 8)
                info = {**boot.EXPECTED, 'unlocked': 'yes', 'battery-soc-ok': 'yes',
                        'slot-unbootable:a': 'no', 'partition-size:boot_a': '0x6000000',
                        'slot-retry-count:a': '0' if writes and case == 'no-retries' else '6'}
                if case == 'slot':
                    info['current-slot'] = 'b'
                out = argv[4] + ': ' + info[argv[4]] + '\n'
            else:
                expected = (['flash', 'boot_a', str(image)] if not writes else ['reboot'])
                assert argv[1:] == ['-s', 'fixture', *expected]
                writes.append(argv[3])
                if case == 'write-timeout':
                    raise boot.subprocess.TimeoutExpired(argv, 110)
                kwargs['stdout'].write(b"Writing 'boot_a' OKAY\n" if len(writes) == 1 else b'OKAY\n')
                out = ''
            return SimpleNamespace(stdout=out, returncode=0)

        with patch.object(boot, 'PAIR', target), patch.object(boot, 'snapshot', snapshot), \
             patch.object(boot, 'reattach_bootloader', recover), patch.object(boot.time, 'sleep'), \
             patch.object(boot.shutil, 'which', return_value=__file__), \
             patch.object(boot.subprocess, 'run', execute):
            def invoke():
                boot.flash_once(folder, image, 'ABC123', digest(image.read_bytes()),
                                fastboot_port={'range': -1, 'implicit': None}.get(case, hub),
                                recover_link=case != 'disabled')
            try:
                invoke()
            except (ValueError, boot.subprocess.TimeoutExpired):
                assert not success
            else:
                assert success
            if writes:
                try:
                    invoke()
                except ValueError as error:
                    assert str(error) == 'Already attempted'
                else:
                    raise AssertionError('Repeated write')
            assert writes == (['flash', 'reboot'] if success else ['flash'] if bad_post else [])
            assert len(resets) == int(stalled and case != 'disabled')
            if case == 'reattach':
                assert queries.count('product') == 3  # partial read, full retry, post-write
            assert target.read_text() == original


for scenario in ('ok', 'guest', 'wrong', 'two', 'slot', 'range', 'moved', 'implicit',
                 'post-move', 'no-retries', 'reattach', 'replaced', 'still-stalled',
                 'no-return', 'post-timeout', 'write-timeout', 'disabled'):
    exercise(scenario)
print('Fastboot mock: paired hub, immutable pairing, exact boot_a, one write and post-write checks OK')
