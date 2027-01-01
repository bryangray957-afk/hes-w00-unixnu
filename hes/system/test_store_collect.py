"""Offline fake transport. No call to adb or hardware."""
import re
import subprocess
import unittest
from unittest.mock import patch
import store_collect as c

class Fake:
    def __init__(self):
        self.boot='12345678-1234-1234-1234-123456789abc'
        self.fields=c.EXPECTED.copy()
        self.commands=[]
        self.digest=b'1'*64+b'  -\n'
        self.next=c.OFFSET
        self.corrupt=False
        self.short=False
    def __call__(self,cmd,timeout=60):
        self.commands.append(cmd)
        if cmd==c.GUARD:return ('\n'.join(self.fields+[self.boot,'checked'])+'\n').encode()
        if 'sha256sum' in cmd:
            assert 'set -o pipefail' in cmd and 'skip=62652287 count=4194433 ' in cmd
            return b'4194433+0 records in\n4194433+0 records out\n'+self.digest
        m=re.fullmatch(r'busybox dd if=/dev/block/(sda65|sda) bs=4096 skip=(\d+) count=(\d+) iflag=direct',cmd)
        assert m
        at,n=map(int,m.groups()[1:])
        if m[1]=='sda':
            name='primary' if not at else 'backup'
            data=(c.run/'postboot'/f'new-{name}.bin').read_bytes()
            return bytes(len(data)) if self.corrupt else data
        if at==0:
            assert n==1
            with c.image.open('rb') as f:return f.read(c.B)
        assert at==self.next and n<=c.CHUNK and at+n<=c.OFFSET+c.COUNT
        self.next+=n
        return bytes(n*c.B-int(self.short))

class Check(unittest.TestCase):
    def test_plan(self):
        with patch.object(c.subprocess,'check_output') as call:
            c.adb(c.GUARD)
            self.assertEqual(call.call_args.args[0],c.ADB[:3]+['shell','-T',c.GUARD])
        for off,n in [(0,2),(c.OFFSET-1,1),(c.OFFSET,0),(c.OFFSET,c.COUNT+1),(c.OFFSET+c.COUNT,1)]:
            with self.assertRaises(ValueError):c.dd(c.DEVICE,off,n)
        with self.assertRaises(ValueError):c.dd('/dev/block/sda63',0,6)

    def test_guard(self):
        for i in range(len(c.EXPECTED)):
            f=Fake()
            f.fields[i]='changed'
            with self.assertRaises(ValueError):c.collect(f)
            self.assertEqual(f.commands,[c.GUARD])
        f=Fake()
        f.corrupt=True
        with self.assertRaises(ValueError):c.collect(f)

    def test_mount_filter(self):
        # Run only the awk expression with synthetic stdin, no shell or /proc reads.
        rule=re.search(r"""awk -v d=".*?" '(.*?)' "\$m" """.strip(),c.GUARD)[1]
        for row,allowed in [('',False),('1 2 8:1 / / rw',True),
                            ('1 2 259:96 / /mnt rw',False),
                            ('1 2 8:1 / /mnt rw - ext4 /dev/block/sda65 rw',False),
                            ('1 2 8:1 / /mnt rw - ext4 /dev/block/by-name/unixnu rw',False)]:
            code=subprocess.run(['awk','-v','d=259:96',rule],input=row,text=True).returncode
            self.assertEqual(code==0,allowed)

    def test_record_counts(self):
        good=b'2+0 records in\n2+0 records out\n'
        digest=b'a'*64+b'  -\n'
        for stats in (b'',good[:-3],good+good,good.replace(b'2+',b'1+'),
                      good.replace(b'+0',b'+1'),good.replace(b'2+',b'3+')):
            with self.assertRaises(ValueError):c.parse_digest(stats+digest,2)
        with self.assertRaises(ValueError):c.parse_digest(good+digest+digest,2)
        self.assertEqual(c.parse_digest(digest+good,2),'a'*64)

    def test_digest_pipe(self):
        import hashlib
        # Replace the entire device command with a stdin-only local dd.
        with patch.object(c,'dd',return_value='dd bs=4096 count=2'):
            cmd=c.digest_command()
        for n in (8192,4096,8191):
            data=b'Q'*n
            r=subprocess.run(['bash','-c',cmd],input=data,capture_output=True,check=True)
            self.assertNotIn(b'Q'*32,r.stdout+r.stderr)
            if n==8192:self.assertEqual(c.parse_digest(r.stdout,2),hashlib.sha256(data).hexdigest())
            else:
                with self.assertRaises(ValueError):c.parse_digest(r.stdout,2)

    def test_disconnect(self):
        f=Fake()
        f.short=True
        with self.assertRaises(ValueError):c.WindowReader(f).read(c.B)
        f.digest=b'bad'
        with self.assertRaises(ValueError):c.collect(f)
        def dropped(cmd,timeout=0):
            if timeout==1200:raise subprocess.TimeoutExpired(cmd,timeout)
            return f(cmd)
        with self.assertRaises(subprocess.TimeoutExpired):c.collect(dropped)

    @patch.object(c,'zero_digest',return_value='0'*64)
    def test_digest(self,_):
        f=Fake()
        r=c.collect(f)
        self.assertFalse(r['all_bytes_zero'] or r['write_authorized'] or r['detail_verified'])
        self.assertEqual(f.next,c.OFFSET)
        def reboot(cmd,timeout=0):
            if timeout==1200:f.boot='abcdefab'+f.boot[8:]
            return f(cmd)
        with self.assertRaisesRegex(ValueError,'reboot'):c.collect(reboot)
        with patch.object(c,'scan',return_value={'sha256':'2'*64}):
            with self.assertRaisesRegex(ValueError,'mismatch'):c.collect(f,bytes([7])*32)

    def test_full(self):
        f=Fake()
        digest=c.zero_digest()
        f.digest=digest.encode()+b'  -\n'
        with patch.object(c,'zero_digest',return_value=digest):
            r=c.collect(f,bytes([7])*32)
        self.assertTrue(r['all_bytes_zero'] and r['detail_verified'])
        self.assertFalse(r['write_authorized'])
        self.assertEqual(f.next,c.OFFSET+c.COUNT)
        self.assertEqual(f.commands.count(c.GUARD),3)
        self.assertIn('skip=66846591 count=129 ',f.commands[-5])

if __name__=='__main__':unittest.main(verbosity=2)
