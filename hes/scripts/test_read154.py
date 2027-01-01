from unittest import TestCase
from read154 import decode, records

GOOD = (b"HES154-000000670008000700000002000000000000034000000005"
        b"000100FF000000E0000004000000000F-971A47CC")


class ReportTests(TestCase):
    def test_known(self):
        record = decode(GOOD)
        self.assertTrue(record["software_trial_ok"])
        self.assertEqual(record["rows"]["D"], ["000100FF", "000000E0"])
        self.assertEqual(record["seconds"], 15)

    def test_splits(self):
        r = decode(GOOD)
        for n in range(len(GOOD)+1):
            self.assertEqual(list(records([b"junk"+GOOD[:n], GOOD[n:]+GOOD])), [r,r])
        self.assertEqual(list(records([bytes([x]) for x in GOOD])), [r])

    def test_corruption(self):
        for i in range(len(GOOD)):
            bad = GOOD[:i]+bytes([GOOD[i]^1])+GOOD[i+1:]
            with self.assertRaises(ValueError):
                decode(bad)
            self.assertEqual(list(records([bad, GOOD[:43], GOOD])), [decode(GOOD)])
        self.assertEqual(list(records([b"X"*20000,GOOD[:-1]])), [])
