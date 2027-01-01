"""Validate guest-only settings and exercise the noninteractive AppKit probe."""
import plistlib
import re
import subprocess
from hes_large_seed import AGENT, DOCK, PREF, settings

base = dict(tilesize=64, autohide=False, orientation='bottom')
values = settings(base)
assert base['tilesize'] == 64 and values[DOCK] == {**base, 'tilesize':80}
assert values[PREF/'.GlobalPreferences.plist'] == {'NSTableViewDefaultSizeMode':3}
finder = values[PREF/'com.apple.finder.plist']
for view in ('DesktopViewSettings', 'StandardViewSettings'):
    assert finder[view]['IconViewSettings']['textSize'] == 16
assert finder['StandardViewSettings']['ListViewSettings']['iconSize'] == 32
job = plistlib.loads(plistlib.dumps(values[AGENT]))
assert job['LimitLoadToSessionType'] == 'Aqua' and 'KeepAlive' not in job
assert job['RunAtLoad'] and job['Label'] == AGENT.stem
program = job['ProgramArguments']
assert program[:2] == ['/bin/sh','-c'] and 'givingUpAfter:60' in program[-1]
subprocess.run(['/bin/sh','-n','-c',program[2]], check=True)
probe = subprocess.check_output(['/usr/bin/osascript','-l','JavaScript','-e',program[-1],'read'],text=True)
assert re.fullmatch(r'\d+ × \d+ pt\n[\d.]+× AppKit\n\d+ × \d+ px\n',probe), probe
print('Guest preferences and noninteractive host screen query passed')
