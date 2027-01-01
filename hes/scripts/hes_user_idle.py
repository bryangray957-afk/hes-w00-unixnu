"""User launch policy for the nonpersistent, single-login HES M6 guest."""
from hashlib import sha256
from pathlib import Path
import plistlib

DIR = Path('private/var/db/com.apple.xpc.launchd')
BASE = '3693bd94ab3254c8552f5c9850e9d73d2afc810e4e194a2cf8206b1f616d98a7'
NAME = 'disabled.501.plist'
# Both labels were already present in the system policy. 26C5035r ships
# them as LaunchAgents, so the user bootstrap needs its own two entries.
POLICY = {k: True for k in ('com.apple.mediaanalysisd', 'com.apple.photoanalysisd')}
DATA = plistlib.dumps(POLICY, fmt=plistlib.FMT_BINARY)
AGENT = Path('Library/LaunchAgents/local.hes.orientation.plist')
HELPER = '/System/Library/Filesystems/apfs.fs/Contents/Resources/apfs_boot_util'
ARG = '--hes-landscape'
LOGIN = plistlib.dumps(dict(Label=AGENT.stem, RunAtLoad=True, LimitLoadToSessionType='Aqua',
                           ProgramArguments=[HELPER, ARG]),fmt=plistlib.FMT_BINARY)


def verify_seed(mount,landscape=False):
    folder = mount / DIR
    stat = folder.lstat()
    assert folder.resolve() == folder and stat.st_uid == 0 and not stat.st_mode & 0o022
    original = (folder / 'disabled.plist').read_bytes()
    assert len(original) == 1514 and sha256(original).hexdigest() == BASE
    assert POLICY.items() <= plistlib.loads(original).items()
    assert not (folder / NAME).exists() and not (folder / NAME).is_symlink()
    if landscape:
        place=mount / AGENT
        parent=place.parent.lstat()
        assert place.parent.resolve()==place.parent and place.parent.is_dir()
        assert parent.st_uid==0 and not parent.st_mode & 0o022
        assert not place.exists() and not place.is_symlink()


def header(landscape=False):
    values = ','.join(str(b) for b in DATA)
    text=(f'#define HES_AGENT_BASE "{BASE}"\n'
          f'static const unsigned char hes_agent_plist[]={{{values}}};\n'
          '#include "hes-user-idle.h"\n')
    if landscape:
        data=','.join(str(b) for b in LOGIN)
        text+=(f'#define HES_LAND_ARG "{ARG}"\n'
               f'#define HES_LAND_PLIST "{AGENT.name}"\n'
               f'static const unsigned char hes_land_plist[]={{{data}}};\n'
               '#include "hes-landscape.h"\n')
    return text
