"""Mock-only checks for the D243 post-trial refresh."""
from unittest.mock import patch
from refresh243 import restore_exhausted

def simulate(count, fail=''):
    calls=[]
    states=iter([count,count,7])
    def fb(flag,serial,command,arg):
        assert (flag,serial)==('-s','test')
        if command=='getvar':
            return arg+': '+{'hw-revision':'20000','battery-soc-ok':'yes','unlocked':'yes',
                              'partition-size:boot_a':'0x6000000'}[arg]
        calls.append((command,arg))
        if fail==arg: raise ValueError('mock')
        return 'OKAY'
    def adb(serial,cmd):
        if cmd==fail: return 'failed'
        return 'KBL native VFS' if cmd=='help' else 'KBL-owned errorcount cleared and verified'
    with patch('refresh243.Path.read_text',return_value='{"serial":"test"}'):
        try:
            state=restore_exhausted('test',fb,lambda *args:None,adb=adb,
                probe=lambda *args:dict(retries=next(states)),pause=lambda _:None)
            assert not fail and state['retries']==(count or 7)
        except ValueError:
            assert fail
    return calls

actions=[('oem','kbladb'),('set_active','b'),('set_active','a')]
assert simulate(0)==actions and simulate(0,'b')==actions
assert simulate(0,'help')==actions[:1] and simulate(0,'clear errorcount')==actions[:1]
for i in range(1,8): assert simulate(i)==[]
print('D243 automatic counter refresh, nonzero skip, KBL failure and B failure recovery passed')
