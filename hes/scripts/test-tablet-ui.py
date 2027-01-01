"""Check the actual guest payload without attempting any real display switch."""
import plistlib
from pathlib import Path
from hes_large_seed import settings, FB, AGENT, DOCK, SYSTEM_PREF, PREF

cfg=settings({'tilesize':64,'orientation':'bottom','autohide':False},native=True,
             chinese=True,recovery=True,trial=False,tablet=True)
dock=plistlib.loads(plistlib.dumps(cfg[DOCK],fmt=plistlib.FMT_BINARY))
assert dock == {'tilesize':80,'orientation':'bottom','autohide':False}
assert 'persistent-apps' not in dock and 'persistent-others' not in dock
for f in [SYSTEM_PREF,PREF/'.GlobalPreferences.plist']:
    assert cfg[f]['AppleLanguages']==['zh-Hans','en']
assert AGENT not in cfg and cfg[FB]==Path(__file__).with_name('guest-fastboot.command').read_bytes()
assert b'CGDisplaySetDisplayMode' not in plistlib.dumps({str(k):v for k,v in cfg.items()},fmt=plistlib.FMT_BINARY)
print('Default Dock, zh-Hans, desktop Fastboot and no display LaunchAgent verified')
