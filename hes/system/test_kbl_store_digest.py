"""Offline only, no adb calls."""
import contextlib,hashlib,io,json,re,unittest
import kbl_store_digest as k
from verify_kbl_store import verify

class Fake:
    def __init__(self):
        self.name=None
        self.runs=[]
        self.short=False
        self.fail=False
        self.mount=''
        self.cache={}
    def __call__(self,cmd):
        if cmd=='help':return 'KBL native VFS'
        if cmd=='mount':return self.mount
        if cmd=='ls /':return 'dev/'+('\n'+self.name[1:] if self.name else '')
        if cmd.startswith('stat /dev/block/by-name/'):
            n={'unixnu':274877906944,'userdata':216830836736,'efisp':71303168}[cmd.split('/')[-1]]
            return 'type=block size='+str(n)
        if cmd.startswith('dd '):
            assert self.name is None
            m=re.fullmatch(r'dd if=/dev/block/by-name/unixnu of=(/hescheck[0-9a-f]{16}) bs=4096 skip=(\d+) count=(\d+)',cmd)
            self.name=m[1]
            self.off,self.count=int(m[2]),int(m[3])
            self.runs.append((self.off,self.count))
            if self.fail:raise OSError('simulated failed transfer')
            return ''
        assert self.name and cmd.split()[1]==self.name
        if cmd.startswith('stat '):return 'type=file size='+str(self.count*k.B-int(self.short))
        if cmd.startswith('rm '):
            self.name=None
            return ''
        assert cmd.startswith('sha256sum ')
        if self.off==0:
            with k.image.open('rb') as f:d=hashlib.sha256(f.read(k.B)).hexdigest()
        elif self.off+self.count==k.LIMIT:d='f'*64
        else:
            if self.count not in self.cache:self.cache[self.count]=hashlib.sha256(bytes(self.count*k.B)).hexdigest()
            d=self.cache[self.count]
        return d+'  '+self.name

class Checks(unittest.TestCase):
    def test_bounds(self):
        for o,n in [(k.START-1,1),(k.LIMIT,1),(k.LIMIT-1,2),(0,2),(k.START,8193)]:
            with self.assertRaises(ValueError):k.chunk(None,o,n)
    def test_fail(self):
        for attr in ('short','fail','mount'):
            f=Fake()
            setattr(f,attr,True)
            with self.assertRaises((ValueError,OSError)):k.header(f)
            self.assertIsNone(f.name)
    def test_complete(self):
        f=Fake()
        out=io.StringIO()
        with contextlib.redirect_stdout(io.StringIO()):k.scan(f,4096,out)
        result=json.loads(out.getvalue().splitlines()[-1])
        self.assertEqual(result['nonzero_chunks'],1)
        self.assertFalse(result['write_authorized'])
        self.assertEqual(f.runs[1:-1],[(x,min(4096,66846720-x)) for x in range(62652287,66846720,4096)])
        self.assertIsNone(f.name)

    def test_replay(self):
        out=io.StringIO()
        with contextlib.redirect_stdout(io.StringIO()):k.scan(Fake(),4096,out)
        rows=out.getvalue().encode().splitlines(keepends=True)
        result=verify(rows)
        self.assertEqual(result['nonzero_chunk_ranges'],[[66846591,66846720]])
        self.assertEqual(result['byte_length'],17180397568)
        self.assertEqual(result['chunks'],1025)
        for altered in [rows[:-1],rows[1:],rows[:1]+rows,rows+rows[-1:],
                        rows[:-2]+rows[-1:],rows[:-1]+[b'{}'],
                        [rows[0].replace(b'true',b'false')]+rows[1:]]:
            with self.assertRaises(ValueError):verify(altered)

if __name__=='__main__':unittest.main()
