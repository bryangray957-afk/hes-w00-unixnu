"""Compare reported 2x sizes with every mode returned by JXA on this host."""
import re
import subprocess
from hes_large_seed import settings, AGENT, SYSTEM_PREF, PREF
prefs = settings({'tilesize':64}, native=True, chinese=True, recovery=True)
for f in [SYSTEM_PREF,PREF/'.GlobalPreferences.plist']:
    assert prefs[f]['AppleLanguages']==['zh-Hans','en']
args = prefs[AGENT]['ProgramArguments']
assert args[:2]==['/bin/sh','-c']
subprocess.run(['/bin/sh','-n','-c',args[2]], check=True)
assert 'CGDisplaySetDisplayMode' not in args[-1] and 'CGConfigure' not in args[-1]
lines = subprocess.check_output(['osascript','-l','JavaScript','-e',args[-1],'read'],text=True).splitlines()
assert len(lines)>4
retina, hidden = [], []
for row in lines[4:]:
    w,h,pw,ph=map(int,re.match(r'(\d+)×(\d+) pt / (\d+)×(\d+) px /',row).groups())
    if (2*w,2*h)==(pw,ph):
        choices = hidden if '[非桌面]' in row else retina
        name = f'{w}×{h}'
        if name not in choices: choices.append(name)
assert lines[2]=='HiDPI '+('、'.join(retina) or '无')
assert lines[3]=='非桌面 2× '+('、'.join(hidden) or '无')
print(f'{len(lines)-4} mode rows checked independently, {len(retina)} usable 2x sizes; guest script is read-only')
