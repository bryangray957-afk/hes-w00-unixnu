"""Check generated HES probe, linked EFI strings, and the sampling loop with mocked hardware."""
from pathlib import Path
import re
import subprocess
import tempfile

u = Path('private/silicium')
c = (u/'Platforms/Honor/hesPkg/DarwinBoot/DarwinBoot.c').read_text()
probe = c[c.index('// HES-W00, before ExitBootServices.'):c.index('  DEBUG ((DEBUG_ERROR, "kernel   va')]
assert 'MmioWrite' not in probe and 'SetWatchdogTimer' not in probe
assert re.findall(r'0x8600[0-9A-Fa-f]{4}', probe) == ['0x86000006']
assert probe.count('smc #0') == 1
efi = (u/'Build/hesPkg/DEBUG_CLANGPDB/AARCH64/hesPkg/DarwinBoot/DarwinBoot/OUTPUT/DarwinBoot.efi').read_bytes()
for label in (b'D89 EFI %lu ms', b'D89 EFI ERR', b'D89 APSS READ', b'D89 EN %x BARK %x BITE %x',
              b'D89 %u ST %08x RC %x X1 %lx X2 %lu', b'D89 LEAVING PROBE'):
    assert label in efi, label
assert b'D88 FW' not in efi
probe = probe[:probe.index('register UINT64 R0')] + 'sample();\n' + probe[probe.index('DEBUG ((DEBUG_ERROR, "D89 %u'):]
mock = r'''
#include <assert.h>
#include <stddef.h>
#include <stdint.h>
typedef uint64_t UINT64, UINTN;
typedef uint32_t UINT32;
typedef int EFI_STATUS;
#define CONST const
#define VOID void
#define EFI_ERROR(x) ((x)!=0)
#define DEBUG(x) ((void)0)
typedef struct Timer { int (*GetTimerPeriod)(struct Timer *,UINT64 *); } EFI_WATCHDOG_TIMER_ARCH_PROTOCOL;
static int gEfiWatchdogTimerArchProtocolGuid, mode, reads, seconds, count, periods;
static int period(struct Timer *t, UINT64 *p) { periods++; *p=600000000; return mode==2; }
static int locate(int *g, void *r, void **t) {
  static struct Timer timer={period};
  if (mode==1) return 1;
  *t=&timer; return 0;
}
static int stall(UINTN us) { assert(us==1000000); seconds++; return mode==3; }
static struct {int (*LocateProtocol)(int *,void *,void **); int (*Stall)(UINTN);} bs={locate,stall}, *gBS=&bs;
static UINT32 MmioRead32(UINTN addr) {
  const int offsets[]={8,16,20,12};
  assert(addr==0x17600000+offsets[reads<3?reads:3]); reads++; return 0;
}
static void sample(void) {
  assert(seconds==(count<7?5*count:35+count-7)); count++;
}
static void run(void) {
''' + probe + r'''
}
int main(void) {
  for(mode=0;mode<4;mode++){
    reads=seconds=count=periods=0; run();
    assert(periods==(mode!=1)); assert(reads==3+count);
    assert(count==(mode==3?1:28)); assert(seconds==(mode==3?1:55));
  }
}
'''
with tempfile.TemporaryDirectory() as folder:
    binary = Path(folder)/'probe'
    subprocess.run(['cc','-x','c','-','-o',binary],input=mock,text=True,check=True)
    subprocess.run([binary],check=True)
print('D89 EFI, APSS read addresses, status-only SMC, sampling and failures OK')
