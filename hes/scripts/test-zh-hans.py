"""The Chinese variant changes only the two language lists."""
from hes_large_seed import settings, SYSTEM_PREF, PREF
import plistlib

dock = {'tilesize':64, 'orientation':'bottom'}
base = settings(dock, native=True)
localized = settings(dock, native=True, chinese=True)
assert str(SYSTEM_PREF) == 'Library/Preferences/.GlobalPreferences.plist'
for path in (SYSTEM_PREF, PREF/'.GlobalPreferences.plist'):
    prefs = plistlib.loads(plistlib.dumps(localized[path],fmt=plistlib.FMT_BINARY))
    assert prefs.pop('AppleLanguages') == ['zh-Hans','en']
    assert prefs == base.get(path,{})
    if prefs:
        localized[path] = prefs
    else:
        del localized[path]
assert localized == base
print('Language-only delta verified for guest system and account')
