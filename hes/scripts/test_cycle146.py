import unittest
from unittest.mock import patch
from hashlib import sha256
from pathlib import Path
from tempfile import TemporaryDirectory
import cycle146 as lab


class Cycle(unittest.TestCase):
    def test_cycle(self):
        for case in ('ok', 'wrong', 'low', 'hash', 'slot', 'stuck', 'changed', 'flash_error','early','multiple','successful','unbootable'):
            with self.subTest(case=case), TemporaryDirectory() as tmp, patch.object(lab,'ROOT',Path(tmp)), patch.object(lab,'time') as t:
                t.time.return_value = 1000
                t.monotonic.side_effect = range(0,1000,1 if case=="early" else 10)
                dest = Path(tmp)/'private/hes-d146/hes-w00-d146-debug-v4.img'
                dest.parent.mkdir(parents=True)
                dest.write_bytes(b'test')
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
                        count=2 if case=='low' else 6
                        if 'offline' in ops:count-=2 if case=='multiple' else 1
                        values.update({'slot-successful:a':'yes' if case=='successful' else 'no',
                                       'slot-unbootable:a':'yes' if case=='unbootable' else 'no',
                                       'slot-retry-count:a':str(count)})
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
                    if case not in ('stuck','changed','flash_error','early','multiple'):self.assertFalse(ops)
                    if case=='flash_error':self.assertEqual(ops,['flash'])


if __name__=='__main__':unittest.main()
