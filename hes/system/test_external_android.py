"""Offline M6sKO1 checks. Fake transport rejects commands other than bounded reads."""
import io
import unittest
import re
import external_android as ext
from test_store_collect import Fake

class Device(Fake):
    def __init__(self):
        super().__init__()
        self.after = self.boot
        self.difference = None
        self.blob = None
        self.at = ext.start
    def __call__(self, cmd):
        if cmd.startswith('getprop '):
            return b'_a\n1\n'
        if cmd.startswith('busybox dd if=/dev/block/sda65 ') and ' skip=0 ' not in cmd:
            m = re.fullmatch(r'busybox dd if=/dev/block/sda65 bs=4096 skip=(\d+) count=(\d+) iflag=direct',cmd)
            assert m
            off,n = map(int, m.groups())
            assert off == self.at and off+n <= ext.end
            self.at += n
            if self.at == ext.end:
                self.boot = self.after
            if self.blob is not None:
                return self.blob[(off-ext.start)*ext.B:(self.at-ext.start)*ext.B]
            return bytes(n*ext.B - int(self.short))
        data = super().__call__(cmd)
        if ' skip=124636672 ' in cmd and self.difference is not None:
            i = self.difference
            data = data[:i]+bytes([data[i]^1])+data[i+1:]
        return data

class Checks(unittest.TestCase):
    def test_bounds(self):
        for off,n in [(ext.start-1,1),(ext.end-1,2),(ext.end,1),(ext.start,0),(ext.start,1025),(ext.start,True)]:
            with self.assertRaises(ValueError):
                ext.page_read(None,off,n)
    def test_zero(self):
        d = Device()
        d.difference = 505*ext.B
        backup = io.BytesIO()
        self.assertEqual(ext.compare(d, ext.guard(d), backup=backup),ext.ZERO_HASH)
        self.assertEqual(backup.tell(),ext.size)
        self.assertEqual(d.at,ext.end)
    def test_mismatch(self):
        for i in [0,4*ext.B,505*ext.B-1,505*ext.B+16,511*ext.B]:
            d=Device()
            d.difference=i
            with self.assertRaises(ValueError):
                ext.guard(d)
        for field, value in [('short',True),('blob',b'X'*(ext.CHUNK*ext.B)),('after','11111111-1111-1111-1111-111111111111')]:
            d=Device()
            setattr(d,field,value)
            with self.assertRaises(ValueError):
                ext.compare(d,ext.guard(d))
    def test_readback(self):
        ext.local()
        data=ext.SIDE.read_bytes()
        d=Device()
        d.blob=data
        self.assertEqual(ext.compare(d,ext.guard(d),data),ext.SIDE_HASH)
        d=Device()
        d.blob=data[:-1]+bytes([data[-1]^1])
        with self.assertRaises(ValueError):
            ext.compare(d,ext.guard(d),data)

if __name__=='__main__':
    unittest.main()
