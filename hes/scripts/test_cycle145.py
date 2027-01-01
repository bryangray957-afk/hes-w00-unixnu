import unittest
from unittest.mock import patch
from hashlib import sha256
from pathlib import Path
from tempfile import TemporaryDirectory
import cycle145 as lab


class Cycle(unittest.TestCase):
    def test_cycle(self):
        for case in ('ok', 'wrong', 'expired', 'hash', 'slot', 'stuck', 'changed', 'flash_error'):
            with self.subTest(case=case), TemporaryDirectory() as tmp, patch.object(lab,'ROOT',Path(tmp)), patch.object(lab,'time') as t:
                t.time.return_value = 1000
                t.monotonic.side_effect = range(1000)
                dest = Path(tmp)/'private/hes-d145/hes-w00-d145-debug-v4.img'
                dest.parent.mkdir(parents=True)
                dest.write_bytes(b'test')
                target=Path(tmp)/'private/d145-work/display/rtc-target'
                target.parent.mkdir(parents=True)
                target.write_text('900' if case=='expired' else '1100')
                ops=[]
                def call(*args):
                    if args==('devices',):
                        if case=='wrong' or (case=='changed' and 'offline' in ops):
                            return 'other fastboot'
                        if 'reboot' in ops and 'offline' not in ops and case!='stuck':
                            ops.append('offline')
                            return ''
                        return 'test fastboot'
                    if args[2]=='getvar':
                        values={'product':'canoe','current-slot':'b' if case=='slot' else 'a','is-userspace':'no'}
                        return args[3]+': '+values[args[3]]
                    ops.append(args[2])
                    if case=='flash_error':raise ValueError()
                def run():
                    lab.cycle('test','x' if case=='hash' else sha256(b'test').hexdigest(),call)
                if case=='ok':
                    run()
                    self.assertEqual(ops,['flash','reboot','offline'])
                else:
                    with self.assertRaises((ValueError,TimeoutError)):run()
                    if case not in ('stuck','changed','flash_error'):self.assertFalse(ops)
                    if case=='flash_error':self.assertEqual(ops,['flash'])


if __name__=='__main__':unittest.main()
