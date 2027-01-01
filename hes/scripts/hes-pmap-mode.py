"""Invalidate and verify XNU objects affected by HES build flags."""
from pathlib import Path
import json,os,sys
root=Path(__file__).resolve().parents[2]
out=root/'upstream/out/hes/macos-27.3-26C5035r/hes_macos/tree/build/xnu/ios-obj/DEVELOPMENT_ARM64_BCM2837'
def current(obj,flag,mode):
    record=obj.with_suffix('.o.json')
    if not obj.is_file() or obj.stat().st_mtime <= 1 or not record.is_file():return False
    args=json.loads(record.read_text().strip().rstrip(','))['arguments']
    return any(x in (flag,'-D'+flag) for x in args)==(os.getenv(mode)=='1')
checks=[('osfmk',name,flag,mode) for name,flag,mode in [('pmap.o','HES_DAILY_DMA=1','HES_DAILY'),('cpu.o','HES_C4=1','HES_C4')]]
checks.append(('bsd','kern_exec.o','HES_M6_SYSTEM_BT=1','HES_REUSE_M6'))
# mockfs is optional (NMOCKFS=0 for the APFS desktop). Check a stale
# object on either transition and require it if the build enabled it.
mock=out/'bsd/DEVELOPMENT/mockfs.h'
if (mock.with_name('mockfs_vnops.o').is_file() or
    (mock.is_file() and any(x.split()[:2]==['#define','NMOCKFS'] and
        len(x.split())>=3 and int(x.split()[2],0)>0 for x in mock.read_text().splitlines()))):
    checks.append(('bsd','mockfs_vnops.o','HES_VM16K=1','HES_VM16K'))
# Include the consumers of vm_shared_region_internal.h. XNU make does
# not reliably rebuild these when only the compiler defines change.
for component,units in (
    ('bsd', ['mach_loader','ubc_subr','vm_unix']),
    ('osfmk', ['arm_init','commpage','pmap','vm_map','vm_shared_region','vm_shared_region_pager']),
):
    checks.extend((component,unit+'.o','HES_VM16K=1','HES_VM16K') for unit in units)
for component,name,flag,mode in checks:
    obj=out/component/'DEVELOPMENT'/name
    if sys.argv[1:]==['prepare']:
        if obj.exists() and not current(obj,flag,mode):
            if name in ('vm_map.o','kern_exec.o'):
                # libpthread consumes vm_map exports and driver preparation
                # reads the kern_exec build record before XNU make.
                # Keep the names available, but force recompilation from source.
                os.utime(obj,(1,1))
            else:
                obj.unlink()
            (out/'mach.development.bcm2837.unstripped').unlink(missing_ok=True)
    elif sys.argv[1:]!=['verify'] or not current(obj,flag,mode):
        raise SystemExit(f'Unexpected {mode} in XNU {name}')
