"""Run DarwinBoot's actual late command-line guards on the host. No device I/O."""
import re
import subprocess
import sys
import tempfile
from pathlib import Path

from hes_handoff import SHORT, CAPACITY, compact, replay, check

ROOT=Path(__file__).resolve().parents[2]
BOOT=ROOT/'private/silicium/Platforms/Honor/hesPkg/DarwinBoot/DarwinBoot.c'
PRELUDE=r'''
#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include <stdlib.h>
#include <assert.h>
#define UINTN size_t
#define UINT32 uint32_t
#define UINT64 uint64_t
#define CONST const
#define VOID void
#define AsciiStrLen strlen
#define AsciiStrStr strstr
#define AsciiSPrint snprintf
#define DEBUG(X)
#define EFI_BAD_BUFFER_SIZE 2
#define GetFirstGuidHob(g) (g)
#define GET_GUID_HOB_DATA_SIZE(h) (((struct hob *)(h))->size)
#define GET_GUID_HOB_DATA(h) (((struct hob *)(h))->words)
struct hob { size_t size; uint32_t words[4]; };
static struct hob mUsb135Guid={8,{0x80303,0x4ffff}},mCb136Guid={8,{0x80010,0x8ff10}},
 mRelease139Guid={8,{0x13908,~0x13908u}},
 mRetained183Guid={16,{0x52001001,~0x52001001u,0x54849849,~0x54849849u}},
 mPlan153Guid={16,{0x15000000,0x40,3,0x13908}};
static const uint32_t mEntry135=0x4ffff;
static uint32_t HesUsb135(void){return 0x4ffff;}
int main(void){
  unsigned tag,slot,wide,valid,n;
  while(scanf("%u %u %u %u %u",&n,&tag,&slot,&wide,&valid)==5){
    struct {char CommandLine[1024]; uint32_t guard;} area={.guard=0xfeed1234}, *Args=&area;
    int Status=0,Check116=8;
    uint64_t Held116=0xb8000000ULL+((uint64_t)(slot-1)<<16);
    uint64_t mPoolSize=wide?0x80000:0x10000;
    mRetained183Guid.size=valid&1?16:8;
    mPlan153Guid.size=valid&2?16:8;
    assert(n<sizeof(area.CommandLine));
    memset(area.CommandLine,'z',n);
'''
POST=r'''
  Fail:
    assert(area.guard==0xfeed1234 && !area.CommandLine[1023]);
    if(Status)puts("failed");else puts(Args->CommandLine+n);
  }
}
'''

def host(source):
    # Replace only the time source and the physical pool fill/flush. Use
    # firmware code for the tag, slot, validity checks, buffer and formatting.
    assert re.search(r'\bCommandLine\[1024\]',source) and CAPACITY==1024
    start=source.index('  if (Check116 == 8 && Held116 != 0) {\n    UINTN Used118')
    end=source.index('  for (UINTN I = 0; I < 15;',start)
    c=source[start:end]
    a,b=c.index('__asm__ volatile'),c.index('UINT32 Tag118')
    c=c[:a]+'Ticks118=tag;\n'+c[b:]
    c=c[:c.index('volatile UINT32 *Words118')]+c[c.index('AsciiSPrint (Args->CommandLine + Used118'):]
    assert c.count('AsciiSPrint')==7
    return PRELUDE+c+POST

def run(source, short, path):
    rows=[(n,t,s,w,3) for n in (826,840,843,853,854)
          for t in [1]+[10**k+1 for k in range(1,10)]+[2147483647]
          for s in (1,99,999,2048) for w in (0,1)]
    rows.extend((826,2147483647,2048,1,v) for v in (0,1,2))
    subprocess.run(['xcrun','clang','-Wall','-Wextra','-Werror','-std=c11',
                    '-x','c','-','-o',path],input=host(source),text=True,check=True)
    lines=subprocess.check_output([path],input=''.join('%d %d %d %d %d\n'%row for row in rows),text=True).splitlines()
    for (n,t,s,w,v),line in zip(rows,lines,strict=True):
        if v!=3:
            assert ('ret183=' in line)==('mod183=' in line)==bool(v&1)
            assert (('hp3=' if short else 'plan153=') in line)==bool(v&2)
            continue
        args='z'*n
        expected,missing=replay(args,short=short,tag=t,slot=s,wide=w)
        assert args+line==expected,(n,t,s,w,short,line,expected[n:])
        if n<=853 and short:assert not missing
        if t==2147483647 and s==2048 and w==1 and n in (826,840,843,853,854):
            print('compact' if short else 'legacy',n,'->',len(expected),'skipped',','.join(missing) or 'none')
    print('DarwinBoot late handoff cases',len(rows),'OK')

if __name__=='__main__':
    if not __debug__:raise SystemExit('requires assertions')
    original=BOOT.read_text()
    if ' hu0=' in original:
        for old,new in SHORT.items():original=original.replace(new+'=',old+'=')
        for old,new in [('usb135','hu'),('cb136','hc'),('plan153','hp3')]:
            original=original.replace(f'AsciiStrStr (Args->CommandLine, " {new}")',
                                      f'AsciiStrStr (Args->CommandLine, "{old}")')
        assert compact(original)==BOOT.read_text()
    elif '--packed' in sys.argv:
        raise ValueError('expected compact DarwinBoot')
    with tempfile.TemporaryDirectory() as tmp:
        run(original,False,Path(tmp)/'handoff')
        run(compact(original),True,Path(tmp)/'handoff')
    keys=tuple(SHORT.values())+('ret183','mod183','rel139')
    body=b''.join(k.encode()+b'\0' for k in keys)
    check('z'*853,body)
    import tomllib
    from hes_handoff import physical_bluetooth_args,check_physical_bluetooth
    source='kernel_args = ["hes-dpu=3","offline-legacy-cpu-present=1","hes-data=2"]'
    line=' '.join(tomllib.loads(physical_bluetooth_args(source))['kernel_args'])
    assert line=='hes-dpu=3 hret=1 vmm-hide=bluetoothd hes-data=2'
    old=body+b'hret\0vmm-hide\0cu.BLTH\0'
    kernel=old+b'/usr/sbin/bluetoothd\0bluetoothd:BT_HCI_TRANSPORT=H4BC:POSIX\0'
    check_physical_bluetooth(line,kernel)
    for extra,data in [('',body),(' hret=1',kernel),(' vmm-hide=other',kernel),
                       (' offline-legacy-cpu-present=1',kernel),('',old),
                       (' exec-env=other:A=B',kernel)]:
        try:check_physical_bluetooth(line+extra,data)
        except ValueError:continue
        raise AssertionError('inconsistent physical controller handoff')
    for invalid in (source+source,source.replace('hes-data','hret'),source.replace('hes-data','vmm-hide')):
        try:physical_bluetooth_args(invalid)
        except ValueError:continue
        raise AssertionError('invalid radio profile accepted')
    print('HES physical radio profile, only bluetoothd, swap retirement and duplicate guards OK')
    for args,data in [('z'*854,body),('x hu0=1',body),('x ret183=2',body),('x',body[4:])]:
        try:check(args,data)
        except ValueError:continue
        raise AssertionError('invalid boot record accepted')
