"""Exercise the generated D90 probe with simulated APSS and PMIC observer channels."""
from pathlib import Path
import re, subprocess, tempfile

u = Path('private/silicium')
c = (u/'Platforms/Honor/hesPkg/DarwinBoot/DarwinBoot.c').read_text()
probe = c[c.index('// D90: pet only'):c.index('  DEBUG ((DEBUG_ERROR, "kernel   va')]
pon = Path('hes/scripts/hes-pon-d90.inc').read_text()
single = 'D92 UEFI SEC' in probe
if single:
    assert 'DEBUG ((' not in probe and 'Shown < 14' in c
    c = c.replace('D92 ', 'D91 ').replace('Shown < 14', 'Shown < 10').replace('HES_HIDE ((', 'DEBUG ((')
    probe = probe.replace('D92 ', 'D91 ').replace('HES_HIDE ((', 'DEBUG ((')
if 'HES_ROW' in c:
    assert 'D91 UEFI SEC' in probe and 'D91 P%02u' in c
    c = re.sub(r'\n      HES_ROW .*?;', '', c)
    probe = re.sub(r'\n      HES_ROW .*?;', '', probe)
assert pon in c
assert re.findall(r'0x8600[0-9A-Fa-f]{4}', probe) == ['0x86000006']
assert probe.count('smc #0') == 1 and probe.count('MmioWrite') == pon.count('MmioWrite') == 1
efi = (u/'Build/hesPkg/DEBUG_CLANGPDB/AARCH64/hesPkg/DarwinBoot/DarwinBoot/OUTPUT/DarwinBoot.efi').read_bytes()
for label in (b'D90 APSS PET', b'D90 %u P%u', b'D90 END', b'D90 PON HEADER ERR', b'PMIC WDT'):
    if not single: assert label in efi, label
assert b'D89 APSS READ' not in efi
if 'D91 DARWINBOOT READY' in c:
    for marker in ['D91 DARWINBOOT READY','D91 UEFI SEC','D91 %u P%u','D91 P%02u','D91 END']:
        if single: marker = marker.replace('D91 ', 'D92 ')
        assert marker.encode('utf-16-le') in efi, marker
probe = probe[:probe.index('register UINT64 R0')] + 'UINT32 R0=0,R1=0,R2=0;\n' + probe[probe.index('DEBUG ((DEBUG_ERROR, "D90 %u'):]
mock = r'''
#include <assert.h>
#include <stdarg.h>
#include <string.h>
#include <stdint.h>
typedef uint64_t UINTN;
typedef uint32_t UINT32;
typedef uint8_t UINT8;
typedef int BOOLEAN;
typedef char CHAR8;
#define TRUE 1
#define FALSE 0
#define STATIC static
#define VOID void
#define CONST const
#define MAX_UINT32 UINT32_MAX
#define EFI_ERROR(x) ((x)!=0)
#define DEBUG(x) output x
#define DEBUG_ERROR 1
static int sec, mode, pets, fed, cmds, polls, found, done, errors;
static UINT32 reg, channel;
static int stall(UINTN us) {
  if(us==1){ polls++; return 0; }
  assert(us==1000000); ++sec; return mode==6;
}
static struct {int (*Stall)(UINTN);} bs={stall}, *gBS=&bs;
static void MemoryFence(void) {}
static void output(int level,const char *fmt,...) {
  if(strstr(fmt,"D90 END")) done++;
  if(strstr(fmt,"ERR")) errors++;
  if(strstr(fmt,"D90 P%02u")) {
    va_list a; va_start(a,fmt);
    assert(va_arg(a,UINT32)==1 && va_arg(a,UINT32)==6 && va_arg(a,UINT32)==0x83);
    assert(strcmp(va_arg(a,const char *),"PMIC WDT")==0);
    va_end(a); found++;
  }
}
static void MmioWrite32(UINTN a,UINT32 v) {
  if(a==0x17600004) {
    assert(v==1 && sec==5*(pets+1)); pets++;
    if(mode==0) fed=sec;
    return;
  }
  assert(a==0x0c4c0020 || a==0x0c4c0040);
  assert((v&~0xff0u)==(1u<<27)); reg=(v>>4)&255; channel=a;
  assert((reg>=0x45 && reg<=0x47) || (reg>=0x4b && reg<=0xbf)); cmds++;
}
static UINT32 MmioRead32(UINTN a) {
  switch(a) {
    case 0x17600008: return mode==5?UINT32_MAX:0;
    case 0x17600010: case 0x17600014: return 0xc7fb5;
    case 0x1760000c: return fed?(sec-fed)*2000:(sec+18)*2000;
    case 0xc400000: return mode==2?0x70000000:0x80050000;
    case 0xc400004: return 3;
    case 0xc403000: case 0xc403004: return 0x74;
    case 0xc403008: return 0x75;
    case 0xc42a000: return 2;
    case 0xc42a004: case 0xc42a008: return 0;
  }
  if(a==channel+8) return mode==3?0:mode==4?0x21:1;
  assert(a==channel+0x18);
  if(reg==0x45) return 1;
  if(reg==0x46) return mode==7?0xc0:0x4d;
  if(reg==0x47) return mode==8?1:0;
  // Last entry straddles either the ring wrap or the bank boundary.
  if(channel==(mode==8?0xc4c0020:0xc4c0040)) return reg==0xbe?4:reg==0xbf?6:0;
  return reg==0x4c?0x83:0;
}
''' + pon + '\nstatic void run(void) {\n' + probe + r'''
}
int main(void) {
  for(mode=0;mode<=8;mode++){
    sec=pets=fed=cmds=polls=found=done=errors=0;
    run();
    assert(done==1 && sec==(mode==6?1:75));
    assert(pets==((mode==5||mode==6)?0:15));
    assert(found==(mode==1||mode==5||mode==8));
    assert(errors==(mode==3||mode==4||mode==7));
    if(mode==0||mode==2||mode==6) assert(cmds==0);
    if(mode==3||mode==4) assert(cmds==1);
    if(mode==3) assert(polls==1000);
  }
}
'''
with tempfile.TemporaryDirectory() as folder:
    binary = Path(folder)/'probe'
    subprocess.run(['cc','-x','c','-','-o',binary],input=mock,text=True,check=True)
    subprocess.run([binary],check=True)
print('D90 APSS cadence, invalid values, SPMI read-only commands, errors, FIFO boundaries OK')
