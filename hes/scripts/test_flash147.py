import hashlib
from pathlib import Path
from tempfile import TemporaryDirectory
from unittest import TestCase
from unittest.mock import patch
import refresh146 as lab

class Flash(TestCase):
    def test_flash(self):
        for rev in (147,148,149,150,151,152,153,154,155,156,157,159,164,165,166,167,168,169,170,171,172,173,174,175,176,177,178,179,180,181,182,183,184,185,186,187,188,189,190,191,192,193,194,195,196,197,198,199,200,201,202):
            self.check_revision(rev)

    def check_revision(self,rev):
        for case in ('ok','hash','change','failure','rounds'):
            with self.subTest(case=case), TemporaryDirectory() as tmp, patch.object(lab,'ROOT',Path(tmp)), patch.object(lab,'state',side_effect=[4,4,7]), patch.object(lab,'reboot_and_verify') as boot:
                p=Path(tmp)/f'private/hes-d{rev}/hes-w00-d{rev}-debug-v4.img'
                p.parent.mkdir(parents=True)
                p.write_bytes(b'd147')
                digest=hashlib.sha256(p.read_bytes()).hexdigest()
                calls=[]
                def fb(*args):
                    calls.append(args[2:])
                    if case=='change':p.write_bytes(b'x')
                    if case=='failure' and args[2]=='flash':raise ValueError()
                def adb(serial,cmd):
                    return 'KBL native VFS' if cmd=='help' else 'KBL-owned errorcount cleared and verified'
                def run():
                    lab.run('test',2 if case=='rounds' else 1,fb,adb,**{f'd{rev}_sha256':'x' if case=='hash' else digest})
                if case=='ok':
                    run()
                    boot.assert_called_once_with('test',7,fb)
                    self.assertEqual(calls[-1],('flash','boot_a',str(p)))
                else:
                    with self.assertRaises(ValueError):run()
                    boot.assert_not_called()
                    if case in ('hash','rounds'):self.assertFalse(calls)
                    if case=='change':self.assertFalse(any(c[0]=='flash' for c in calls))
