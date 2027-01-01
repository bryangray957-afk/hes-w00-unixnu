"""Offline fixtures only. Optional full-size sparse window with one last byte."""
import hashlib
import io
from pathlib import Path
import struct
import sys
import tempfile
import unittest
import zlib
from unittest.mock import patch

import store_backup as s
B=s.B
key=bytes(range(32))

def header(n,seed=key):
    prefix=struct.pack('<8sIIQ32sI',b'SHNGDATA',1,64,n,seed,42)
    return (prefix+struct.pack('<I',zlib.crc32(prefix))).ljust(B,b'\0')

class Backup(unittest.TestCase):
    def test_zero_and_last_byte(self):
        blob=bytes(3*B)
        result=s.scan(io.BytesIO(blob),key,1)
        self.assertTrue(result['all_bytes_zero'])
        self.assertFalse(result['write_authorized'])
        for pos in (B,3*B-1):
            data=bytearray(blob)
            data[pos]=1
            r=s.scan(io.BytesIO(data),key,1)
            self.assertFalse(r['all_bytes_zero'])
            self.assertEqual(r['header'],'zero_header')
            self.assertEqual(r['sha256'],hashlib.sha256(data).hexdigest())

    def test_header(self):
        self.assertEqual(s.status(header(1),key,1),'matching_header')
        self.assertEqual(s.status(header(2),key,1),'other_size_or_seed')
        self.assertEqual(s.status(header(1,key[::-1]),key,1),'other_size_or_seed')
        damaged=bytearray(header(1))
        damaged[56]^=1
        self.assertEqual(s.status(damaged,key,1),'damaged_header')
        damaged[0]^=1
        self.assertEqual(s.status(damaged,key,1),'unrecognized')

    def test_bitmap(self):
        n=1025
        data=bytearray(header(n)+bytes((n+1)*B))
        data[B+127]=128
        data[-B-1]=data[-1]=1
        r=s.scan(io.BytesIO(data),key,n)
        self.assertEqual((r['first_nonzero_data_index'],r['last_nonzero_data_index']),(1023,1024))
        self.assertEqual((r['bitmap_set_bits'],r['nonzero_data_pages'],r['nonzero_pages_with_clear_bit']),(1,2,1))

    def test_bad_input(self):
        for data in (bytes(B-1),bytes(3*B-1),bytes(3*B+1),bytes(B)+b'\x02'+bytes(2*B-1)):
            with self.assertRaises(ValueError):s.scan(io.BytesIO(data),key,1)
        with self.assertRaises(ValueError):s.scan(io.BytesIO(bytes(3*B)),bytes(32),1)
        with tempfile.TemporaryDirectory() as tmp:
            p=Path(tmp)/'backup'
            p.touch()
            link=Path(tmp)/'link'
            link.symlink_to(p)
            for f in (link,Path(tmp),p):
                with self.assertRaises(ValueError):s.inspect(f,p)

    def test_file_checks(self):
        with tempfile.TemporaryDirectory() as tmp,patch.object(s,'seed_key',return_value=key):
            p=Path(tmp)/'window'
            with p.open('wb') as f:f.truncate(s.LENGTH)
            with patch.object(s,'scan',return_value={'sha256':'a'*64}):
                with self.assertRaises(ValueError):s.inspect(p,p,'b'*64)
                self.assertTrue(s.inspect(p,p,'A'*64)['expected_sha256_verified'])
            def change(*args):
                with p.open('ab') as f:f.write(b'a')
                return {}
            with patch.object(s,'scan',side_effect=change):
                with self.assertRaisesRegex(ValueError,'changed'):s.inspect(p,p)

    def test_full_window(self):
        if seed is None:self.skipTest('pass packed root.img for full scan')
        with tempfile.TemporaryDirectory() as tmp:
            p=Path(tmp)/'synthetic'
            with p.open('wb') as f:
                f.seek(s.LENGTH-1)
                f.write(b'X')
            r=s.inspect(p,seed)
            self.assertEqual(r['header'],'zero_header')
            self.assertFalse(r['all_bytes_zero'] or r['write_authorized'])
            self.assertEqual(r['nonzero_data_pages'],1)
            self.assertEqual(r['last_nonzero_data_index'],s.PAGES-1)
            print('Synthetic window only:',r['length'],'bytes, last nonzero page',r['last_nonzero_data_index'])

seed=None
if __name__=='__main__':
    if len(sys.argv)==2 and not sys.argv[1].startswith('-'):seed=Path(sys.argv.pop())
    unittest.main(verbosity=2)
