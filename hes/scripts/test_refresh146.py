import unittest
from unittest.mock import patch
import refresh146 as lab


class Refresh(unittest.TestCase):
    def test_rounds(self):
        for case in ('ok','wrong','clear','b','a','low','changed','return','zero'):
            with self.subTest(case=case):
                events=[]
                def fb(*cmd):
                    events.append(cmd[-1])
                    if cmd[-1]==case:
                        raise TimeoutError()
                def adb(serial,cmd):
                    events.append(cmd)
                    if cmd=='help':return '' if case=='wrong' else 'KBL native VFS'
                    return '' if case=='clear' else 'KBL-owned errorcount cleared and verified'
                n=0 if case=='zero' else 4
                counts=[n,n,5 if case=='low' else 7,4 if case=='changed' else 6,6,7]
                with patch.object(lab,'state',side_effect=counts), patch.object(lab,'reboot_and_verify',side_effect=TimeoutError if case=='return' else [6,6]) as boot:
                    if case in ('ok','zero'):
                        lab.run('id',2,fb,adb)
                        self.assertEqual(events,(['kbladb','help']+['clear errorcount']*3+['b','a'])*2)
                        self.assertEqual(boot.call_count,2)
                    else:
                        with self.assertRaises((TimeoutError,ValueError)):lab.run('id',2,fb,adb)
                        self.assertEqual(boot.call_count,int(case in ('return','changed')))
                        if case in ('a','b'):self.assertEqual(events[-2:],['b','a'])
                        if case in ('clear','wrong'):self.assertNotIn('b',events)
