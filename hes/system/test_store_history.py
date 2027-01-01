"""Negative tests against copies of historical records, no device I/O."""
import unittest
import store_history as h

class History(unittest.TestCase):
    def test_bounds(self):
        result=h.audit()
        self.assertEqual(result['data'],[120162687,124357120])
        self.assertEqual(result['current_occupancy'],'unknown')
        self.assertFalse(result['write_authorized'])
        for snap in result['snapshots']:
            self.assertFalse(snap['overlap_with_data'] or snap['overlap_with_root'])

    def test_partial_segments(self):
        self.assertEqual(h.overlap([225178,225179,233371,233372],h.first,h.stop),[225179,233371])
        self.assertEqual(h.overlap([225179],h.first,h.first+1),[225179])

    def test_mirrors(self):
        post=h.run/'postboot'
        primary=(post/'new-primary.bin').read_bytes()
        backup=bytearray((post/'new-backup.bin').read_bytes())
        for index in (8192+16,-4096+16):
            backup[index]^=1
            with self.assertRaises(ValueError):h.gpt(primary,backup)
            backup[index]^=1

    def test_checkpoint(self):
        cp=bytearray((h.run/'checkpoint.bin').read_bytes())
        cp[192]^=1
        cp[-4096+192]^=1
        with self.assertRaises(ValueError):h.journal(cp)
        cp=(h.run/'postboot/checkpoint.bin').read_bytes()
        with self.assertRaises(ValueError):h.journal(cp[:-1])
        with self.assertRaises(ValueError):h.records(cp,b'')

    def test_sit(self):
        cp=(h.run/'checkpoint.bin').read_bytes()
        sit=bytearray((h.run/'sit.bin').read_bytes())
        k=225179
        ix=k//55
        pos=(ix+4608*((cp[192+ix//8]>>(7-ix%8))&1))*4096+k%55*74
        sit[pos+2]^=1
        with self.assertRaises(ValueError):h.records(cp,sit)
        sit[pos]=1
        self.assertEqual(h.overlap(h.records(cp,sit),h.first,h.stop),[k])

if __name__=='__main__':unittest.main()
