"""Replay the linked platform's actual GR0 detach loop on synthetic registers."""
from pathlib import Path
import subprocess
from uuid import UUID

u = Path('private/silicium')
board = u / 'Platforms/Honor/hesPkg'
qcom = u / 'Silicon/Qualcomm'
lib = qcom / 'QcomPkg/Library/ArmSmmuDetachLib'
sec = (board / 'Sec112/Sec.c').read_text()
darwin = (board / 'DarwinBoot/DarwinBoot.c').read_text()
capture = sec[sec.index('STATIC VOID\nHesSecCapture'):sec.index('#ifndef MDEPKG_NDEBUG')]
assert 'Write' not in capture and 'gBS' not in capture
assert sec.count('PlatformInitialize ();') == 1
assert (sec.index('HesSecCapture (&Samples.Pre') < sec.index('PlatformInitialize ();')
        < sec.index('HesSecCapture (&Samples.Post') < sec.index('Status = InitializeMemory ();')
        < sec.index('BuildGuidDataHob') < sec.index('LoadDxeCoreFromFv'))
assert darwin.index('D112 %a') < darwin.index('D111 ENTRY') < darwin.index('D110 FW')
assert darwin.index('HesEarly ();') < darwin.index('gBS->LocateProtocol (&gUniXNULoaderProtocolGuid')
out = u / 'Build/hesPkg/DEBUG_CLANGPDB'
guid = UUID('de341137-0e30-4f36-b84e-58971593db31').bytes_le
assert guid in (out / 'FV/SILICIUM_UEFI.fd').read_bytes()[:1048576]
efi = (out / 'AARCH64/hesPkg/DarwinBoot/DarwinBoot/OUTPUT/DarwinBoot.efi').read_bytes()
assert guid in efi and b'D112 %a S' in efi and b'D112 RAW' in efi
linked = (out / 'AARCH64/hesPkg/Sec112/Sec/OUTPUT/Sec.inf').read_text()
assert 'KaanapaliPkg/Library/PlatformSecLib' in linked and 'QcomPkg/Library/ArmSmmuDetachLib' in linked
platform = (qcom / 'KaanapaliPkg/Library/PlatformSecLib/PlatformSec.c').read_text()
detach = (lib / 'ArmSmmuDetachLib.c').read_text()
header = (lib / 'SmmuV2.h').read_text()
prefix = Path('hes/scripts/test-route-d110.c').read_text().split('static void delay')[0]
test = prefix + '''
#define STATIC static
#define VOID void
#define IN
#define UINT8 uint8_t
#define UINT16 uint16_t
#define BOOLEAN int
#define FALSE 0
#define TRUE 1
#define ARRAY_SIZE(a) (sizeof(a)/sizeof((a)[0]))
typedef struct {uint32_t a; uint16_t b,c; uint8_t d[8];} EFI_GUID;
#include "hes-sec-d112.h"
_Static_assert(sizeof(HES_SEC_PAIR)==64, "HOB size");
static struct {unsigned NumContextBanks;} SmmuDevice={81};
static unsigned writes;
#define ArmSmmuGr0Read(dev, off) MmioRead32(0x15000000+(off))
#define ArmSmmuGr0Write(dev, off, v) do {assert((off)<4096);regs[(off)/4]=(v);writes++;}while(0)
#define ArmInvalidateTlb() ((void)0)
#define ArmSmmuFreeContextBank(i) ((void)0)
#define ArmSmmuDetach ArmSmmuDetachAll
''' + header[header.index('#define ARM_SMMU_GR0_ID0'):header.index('// ID Register Fields')] + capture
test += detach[detach.index('BOOLEAN\nArmSmmuSkipStream'):detach.index('VOID\nArmSmmuDetach (')]
test += platform[platform.index('VOID\nPlatformInitialize'):] + '''
int main(void) {
  HES_SEC_PAIR t;
  regs[8]=0x4c017e74;regs[9]=0x60000051;regs[0]=0x002d0406;
  regs[513]=0x80000800;regs[769]=5;
  for(unsigned i=0;i<116;i+=115) {
    regs[512+i]=0x80000060;regs[768+i]=0;
    writes=0;
    HesSecCapture(&t.Pre,UINT32_MAX);
    assert(t.Pre.State==8 && t.Pre.Matches==1 && t.Pre.Slot==i);
    assert(t.Pre.Watch==i && t.Pre.RawSmr==0x80000060 && !t.Pre.RawS2cr && !writes);
    PlatformInitialize();
    HesSecCapture(&t.Post,t.Pre.Watch);
    assert(t.Post.State==4 && !t.Post.Matches && t.Post.Slot==UINT32_MAX);
    assert(t.Post.Watch==i && t.Post.RawSmr==0x60 && t.Post.RawS2cr==0x20000);
    assert(writes==2 && regs[513]==0x80000800 && regs[769]==5);
  }
  HesSecCapture(&t.Pre,UINT32_MAX);
  PlatformInitialize();
  HesSecCapture(&t.Post,t.Pre.Watch);
  assert(t.Pre.State==4 && t.Post.State==4 && !t.Post.Watch && writes==2);
  regs[18]=1;reads=0;
  HesSecCapture(&t.Pre,UINT32_MAX);
  assert(t.Pre.State==1 && t.Pre.Watch==UINT32_MAX && reads==4);
  regs[18]=0;regs[512]=UINT32_MAX;
  HesSecCapture(&t.Pre,UINT32_MAX);
  assert(t.Pre.State==3 && t.Pre.Watch==UINT32_MAX);
}
'''
exe = 'private/d112-work/test-sec'
subprocess.run(['clang','-std=c11','-Ihes/scripts','-fsanitize=address,undefined',
                '-x','c','-','-o',exe], input=test, text=True, check=True)
subprocess.run([exe], check=True)
print('D112 SEC and DarwinBoot GUID, platform detach replay, PRE/POST capture OK')
