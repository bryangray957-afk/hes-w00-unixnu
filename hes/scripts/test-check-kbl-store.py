"""No hardware calls. Exercise the KBL probe with fixed mock responses."""
from pathlib import Path
import runpy
import unittest

probe=runpy.run_path(str(Path(__file__).with_name('check-kbl-store.py')))['probe']

class KBL(unittest.TestCase):
    def setUp(self):
        self.commands=[]
        self.active=False
        self.model='canoe'
        self.devices='target fastboot'
        self.help='KBL native VFS'
        self.sizes=dict(unixnu=274877906944,userdata=216830836736,efisp=71303168)
    def fb(self,*args):
        if args==('devices',):return self.devices
        self.assertEqual(args[:3],('-s','target','getvar'))
        k=args[3]
        return k+': '+{'product':self.model,'current-slot':'a','is-userspace':'no'}[k]
    def enable(self):
        self.commands.append('enable')
        self.active=True
    def shell(self,cmd):
        self.commands.append(cmd)
        if cmd=='help':return self.help
        self.assertTrue(cmd.startswith('stat /dev/block/by-name/'))
        return 'type=block size='+str(self.sizes[cmd.split('/')[-1]])
    def check(self):
        return probe('target',self.fb,lambda:self.active,self.enable,self.shell)
    def test_enabled(self):
        self.assertEqual(self.check(),self.help)
        self.assertEqual(self.commands[:2],['enable','help'])
        self.assertEqual(len(self.commands),5)
        self.check()
        self.assertEqual(self.commands.count('enable'),1)
    def test_wrong_target(self):
        self.model='unknown'
        with self.assertRaises(ValueError):self.check()
        self.devices=''
        with self.assertRaises(ValueError):self.check()
        self.assertFalse(self.commands)
    def test_wrong_adb(self):
        self.active=True
        self.help='Android'
        with self.assertRaises(ValueError):self.check()
        self.assertEqual(self.commands,['help'])
    def test_bad_size(self):
        self.sizes['unixnu']-=4096
        with self.assertRaises(ValueError):self.check()
        self.assertEqual(self.commands[-1],'stat /dev/block/by-name/unixnu')

if __name__=='__main__':unittest.main(verbosity=2)
