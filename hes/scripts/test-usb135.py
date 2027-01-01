from pathlib import Path
from uuid import UUID
import subprocess

prefix=Path('hes/scripts/test-route-d110.c').read_text().split('static void delay')[0]
scan=Path('hes/scripts/usb135.inc').read_text()
assert 'Write' not in scan and 'gBS' not in scan
code=prefix+'''
#define STATIC static
#define VOID void
'''+scan+'''
int main(void){
 assert(HesUsb135()==0x1ffff);
 regs[8]=0x4c017e74;regs[9]=0x60000051;regs[0]=0x002d0406;
 regs[512]=0x80000060;
 assert(HesUsb135()==0x4ffff);
 regs[515]=0x80000040;regs[771]=9;
 assert(HesUsb135()==0x80309);
 regs[515]=0x40;regs[771]=0x20009;
 assert(HesUsb135()==0x4ffff);
 regs[627]=0x80000040;regs[883]=80;
 assert(HesUsb135()==0x87350);
 regs[883]=81;assert(HesUsb135()==0x3ffff);
 regs[883]=0x10000;assert(HesUsb135()==0x973ff);
 regs[883]=0x20000;assert(HesUsb135()==0x773ff);
 regs[883]=4;regs[627]=0x80010041;
 assert(HesUsb135()==0x57304);
 regs[513]=0x80000040;assert(HesUsb135()==0x6ffff);
 regs[18]=1;assert(HesUsb135()==0x1ffff);
}
'''
exe='private/d135-work/test-usb135'
subprocess.run(['clang','-std=c11','-fsanitize=address,undefined','-x','c','-','-o',exe],input=code,text=True,check=True)
subprocess.run([exe],check=True)
print('USB SID 0x40 capture checks OK')
u=Path('private/silicium')
board=u/'Platforms/Honor/hesPkg'
sec=(board/'Sec112/Sec.c').read_text()
darwin=(board/'DarwinBoot/DarwinBoot.c').read_text()
assert scan in sec and scan in darwin
assert sec.index('Usb135[0] = HesUsb135') < sec.index('PlatformInitialize ();') < sec.index('Usb135[1] = HesUsb135') < sec.index('BuildGuidDataHob (&mUsb135Guid')
assert darwin.index('mEntry135 = HesUsb135 ();') < darwin.index('HesEarly ();')
assert darwin.index(' heshold117=%u') < darwin.index(' usb135a=%u') < darwin.index('Status = gBS->ExitBootServices')
out=u/'Build/hesPkg/DEBUG_CLANGPDB'
guid=UUID('d1354a21-1eeb-44be-9733-b48a264c1750').bytes_le
assert guid in (out/'FV/SILICIUM_UEFI.fd').read_bytes()[:1048576]
efi=(out/'AARCH64/hesPkg/DarwinBoot/DarwinBoot/OUTPUT/DarwinBoot.efi').read_bytes()
assert guid in efi and b' usb135a=%u usb135b=%u usb135c=%u usb135d=%u' in efi
print('D135 SEC HOB and DarwinBoot handoff checks OK')
start=darwin.index('  {\n    VOID *H = GetFirstGuidHob (&mUsb135Guid);')
end=darwin.index('  DEBUG ((DEBUG_ERROR, "D110 FW S',start)
transfer=darwin[start:end]
code=prefix+'''
#include <string.h>
#define VOID void
#define AsciiStrStr strstr
#define AsciiStrLen strlen
#define AsciiSPrint snprintf
#define GetFirstGuidHob(g) hob
#define GET_GUID_HOB_DATA_SIZE(h) bytes
#define GET_GUID_HOB_DATA(h) h
#define HesUsb135() 0x4ffffu
struct Boot {char CommandLine[128];};
static void emit(struct Boot *Args,UINT32 *hob,UINTN bytes){
  UINT32 mEntry135=0x4ffff;
''' +transfer+'''
}
int main(void){
 struct Boot b={"-v"};
 UINT32 samples[]={0x80309,0x4ffff};
 emit(&b,NULL,8);assert(!strcmp(b.CommandLine,"-v"));
 emit(&b,samples,4);assert(!strcmp(b.CommandLine,"-v"));
 emit(&b,samples,8);
 unsigned a,c,d,e;
 assert(sscanf(b.CommandLine,"-v usb135a=%u usb135b=%u usb135c=%u usb135d=%u",&a,&c,&d,&e)==4);
 assert(a==samples[0] && c==samples[1] && d==c && e==c);
 struct Boot before=b;emit(&b,samples,8);assert(!strcmp(before.CommandLine,b.CommandLine));
 memset(b.CommandLine,'x',127);b.CommandLine[127]=0;
 emit(&b,samples,8);assert(strlen(b.CommandLine)==127 && !strstr(b.CommandLine,"usb135"));
}
'''
subprocess.run(['clang','-std=c11','-fsanitize=address,undefined','-x','c','-','-o',exe],input=code,text=True,check=True)
subprocess.run([exe],check=True)
print('D135 boot arguments round trip and missing/short/duplicate cases OK')
