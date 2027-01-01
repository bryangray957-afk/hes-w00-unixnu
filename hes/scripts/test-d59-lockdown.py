"""Check the D50 crash path and the D59 read-only sysctl binding."""
from pathlib import Path
import re
import subprocess

work = Path('private/d59-work')
source = next(Path('upstream/out/hes').glob('*/*/tree/.cache/xnu-work/bsd/kern/lockdown_mode.c'))
text = ' '.join(source.read_text().split())
for name in ('lockdown_mode_state', 'lockdown_mode_state_public'):
    binding = f'SYSCTL_INT(_security_mac, OID_AUTO, {name}, CTLFLAG_RD | CTLFLAG_LOCKED, &lockdown_mode_state,'
    assert text.count(binding) == 1, name

def disassemble(path):
    return subprocess.check_output(['otool', '-tvV', work / 'stage' / path], text=True)

launchd = disassemble('sbin/launchd')
darwin = disassemble('usr/lib/system/libsystem_darwin.dylib')
# BT08 returns to launchd+0x1f260. BT07, BT04 and BT03 share a dylib base.
for binary, offset, target in [
    (launchd, 0x10001f25c, '_os_lockdown_mode_enabled'),
    (darwin, 0x52d8, '_os_lockdown_mode_enabled.cold.1'),
    (darwin, 0x5304, 'security.mac.lockdown_mode_state_public'),
    (darwin, 0x5318, '_sysctlbyname'),
    (darwin, 0x5344, '___os_lockdown_mode_enabled_block_invoke.cold.1'),
    (darwin, 0x6f24, '_abort_report_np'),
]:
    assert re.search(f'^{offset:016x}\\s+.*' + re.escape(target), binary, re.M), target
print('D50 libsystem query and abort path match. Both D59 names bind the same read-only state.')
