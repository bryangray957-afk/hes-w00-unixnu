import unittest
from unittest.mock import patch
import cycle146 as lab


class Repeat(unittest.TestCase):
    def test_rounds(self):
        for case in ('ok', 'lost_two', 'low', 'changed', 'slot', 'marked', 'early', 'second_drop'):
            with self.subTest(case=case), patch.object(lab,'time') as clock:
                clock.monotonic.side_effect = range(0,1000,1 if case=='early' else 10)
                boots = []
                off = False
                def call(*args):
                    nonlocal off
                    if args == ('devices',):
                        if off:
                            off = False
                            return ''
                        return 'test fastboot'
                    self.assertEqual(args[:2],('-s','test'))
                    if args[2:] == ('reboot',):
                        boots.append(1)
                        off = True
                        return ''
                    self.assertEqual(args[2],'getvar')
                    count = (3 if case == 'low' else 6) - len(boots)
                    if case == 'second_drop':
                        count = [7, 6, 4][len(boots)]
                    if boots and case == 'lost_two':
                        count -= 1
                    if case == 'changed' and boots and clock.monotonic.call_count == 5:
                        count += 1
                    fields = {'product':'canoe','is-userspace':'no',
                              'current-slot':'b' if case=='slot' else 'a',
                              'slot-retry-count:a':str(count),
                              'slot-successful:a':'yes' if case=='marked' else 'no',
                              'slot-unbootable:a':'no'}
                    return args[3]+': '+fields[args[3]]
                if case=='ok':
                    lab.repeat('test',2,call)
                    self.assertEqual(len(boots),2)
                elif case=='second_drop':
                    with self.assertRaisesRegex(ValueError,'6 -> 4, expected 5'):
                        lab.repeat('test',2,call)
                    self.assertEqual(len(boots),2)
                else:
                    with self.assertRaises(ValueError):
                        lab.repeat('test',2,call)
                    self.assertEqual(len(boots),int(case in ('lost_two','early','changed')))


if __name__ == '__main__':
    unittest.main()
