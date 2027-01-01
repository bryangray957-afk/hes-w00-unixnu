from pathlib import Path
from uuid import UUID
import subprocess

scripts=Path('hes/scripts')
probe=(scripts/'cb136.inc').read_text()
assert 'Write' not in probe and 'gBS' not in probe
code=r'''
#include <assert.h>
#include <stdint.h>
#define STATIC static
#define UINT32 uint32_t
#define UINTN uintptr_t
#define CONST const
#define MAX_UINT32 UINT32_MAX
#define VOID void
static unsigned regs[1024],mode,tcr,fsr,attr,reads,flip;
static unsigned MmioRead32(uintptr_t p){
 assert(!(p&3));
 if(p>=0x15000000 && p<0x15001000)return regs[(p-0x15000000)/4];
 reads++;
 switch(p){
 case 0x1500100c:return attr;
 case 0x15083000:return mode^(flip && reads>4);
 case 0x15083030:return tcr;
 case 0x15083058:return fsr;
 default:assert(0);return 0;
 }
}
'''+(scripts/'usb135.inc').read_text()+probe+r'''
int main(void){
 regs[8]=0x4c017e74;regs[9]=0x60000051;regs[10]=0x5211;regs[0]=0x002d0406;
 regs[512]=0x80000060;regs[515]=0x80000040;regs[771]=3;
 unsigned pre=HesUsb135();assert(pre==0x80303);
 assert(HesCb136(0x4ffff,0x4ffff,1)==0x10000 && !reads);
 regs[516]=0x80000070;regs[772]=3;
 assert(HesCb136(pre,pre,0)==0x40000 && !reads);
 regs[516]=0;
 attr=0x1f000;mode=1;tcr=0x803518;fsr=0x400;
 assert(HesCb136(pre,pre,0)==0x80013 && reads==8);
 reads=0;flip=1;assert(HesCb136(pre,pre,0)==0x60000);
 flip=0;fsr=0x402;assert(HesCb136(pre,pre,0)==0x80017);
 regs[515]=0x40;regs[771]=0x20003;attr=0x100ff;tcr=0;fsr=0x400;
 assert(HesCb136(HesUsb135(),pre,1)==0x8ff11);
 mode=0;assert(HesCb136(HesUsb135(),pre,1)==0x8ff10);
}
'''
exe='private/d136-work/test-cb136'
subprocess.run(['clang','-std=c11','-fsanitize=address,undefined','-x','c','-','-o',exe],input=code,text=True,check=True)
subprocess.run([exe],check=True)
print('CB3 guarded pre/post model OK')
u=Path('private/silicium')
board=u/'Platforms/Honor/hesPkg'
sec=(board/'Sec112/Sec.c').read_text()
assert probe in sec
assert sec.index('Cb136[0] = HesCb136') < sec.index('PlatformInitialize ();') < sec.index('Cb136[1] = HesCb136') < sec.index('BuildGuidDataHob (&mCb136Guid')
out=u/'Build/hesPkg/DEBUG_CLANGPDB'
guid=UUID('d1364a21-1eeb-44be-9733-b48a264c1750').bytes_le
assert guid in (out/'FV/SILICIUM_UEFI.fd').read_bytes()[:1048576]
efi=(out/'AARCH64/hesPkg/DarwinBoot/DarwinBoot/OUTPUT/DarwinBoot.efi').read_bytes()
assert guid in efi and b' cb136a=%u cb136b=%u' in efi
print('D136 HOB and DarwinBoot argument checks OK')
darwin=(board/'DarwinBoot/DarwinBoot.c').read_text()
start=darwin.index('  {\n    VOID *H = GetFirstGuidHob (&mCb136Guid);')
end=darwin.index('  DEBUG ((DEBUG_ERROR, "D110 CTRL ',start)
source=r'''
#include <assert.h>
#include <stdint.h>
#include <string.h>
#include <stdio.h>
#define VOID void
#define UINT32 uint32_t
#define UINTN size_t
#define CONST const
#define GetFirstGuidHob(g) data
#define GET_GUID_HOB_DATA_SIZE(h) size
#define GET_GUID_HOB_DATA(h) h
#define AsciiStrLen strlen
#define AsciiStrStr strstr
#define AsciiSPrint snprintf
struct Args136 { char CommandLine[128]; };
static void append(struct Args136 *Args, UINT32 *data,unsigned size){
'''+darwin[start:end]+r'''
}
int main(void){
 struct Args136 b={"-v usb135a=525059"};
 UINT32 pair[]={0x80013,0x8ff11};
 append(&b,NULL,8);append(&b,pair,4);
 assert(!strstr(b.CommandLine,"cb136"));
 append(&b,pair,8);
 unsigned x,y;
 assert(sscanf(b.CommandLine,"-v usb135a=525059 cb136a=%u cb136b=%u",&x,&y)==2);
 assert(x==pair[0] && y==pair[1]);
 struct Args136 before=b;
 append(&b,pair,8);assert(!strcmp(before.CommandLine,b.CommandLine));
 memset(b.CommandLine,'x',127);b.CommandLine[127]=0;
 append(&b,pair,8);assert(strlen(b.CommandLine)==127 && !strstr(b.CommandLine,"cb136"));
}
'''
subprocess.run(['clang','-std=c11','-fsanitize=address,undefined','-x','c','-','-o',exe],input=source,text=True,check=True)
subprocess.run([exe],check=True)
print('D136 boot argument round trip OK')
