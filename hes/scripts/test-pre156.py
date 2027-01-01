from pathlib import Path
import subprocess
base=Path("private/silicium/Platforms/Honor/hesPkg")
sec=(base/"Sec112/Sec.c").read_text()
darwin=(base/"DarwinBoot/DarwinBoot.c").read_text()
start=sec.index('  UINT32 Pre156[6]')
end=sec.index('  UINT32 State159 =' if '  UINT32 State159 =' in sec else '  extern UINT32 gHesRelease139;',start)
assert end < sec.index('  PlatformInitialize ();')
assert 'MmioWrite' not in sec[start:end]
a=darwin.index('  {\n    VOID *H = GetFirstGuidHob (&mPre156Guid);')
b=darwin.index('  // D172 end of firmware diagnostics' if 'D172 end of firmware diagnostics' in darwin else '  for (UINTN I = 0; I < 15;',a)
code=r'''
#include <stdint.h>
#include <assert.h>
#include <stdio.h>
#include <string.h>
#define UINT32 uint32_t
#define UINTN size_t
#define BOOLEAN int
#define FALSE 0
#define CONST const
#define VOID void
#define MAX_UINT32 UINT32_MAX
#define HesUsb135() (fault==1?0:0x80303)
#define HesCb136(a,b,c) (fault==2?0:0x80010)
static unsigned reads,fault;
static unsigned MmioRead32(size_t addr){
 const size_t expected[]={0x1500100C,0x1500180C,0x15083000,0x15083010,0x15083038,0x1508303C};
 unsigned i=reads++;
 assert(i<12 && addr==expected[i%6]);
 return fault==3?~0u:(i%6)+1+(fault==4&&i>=6);
}
static int capture(void){
 unsigned Usb135[]={0x80303},Cb136[]={0x80010};
''' + sec[start:end] + r'''
 return Stable156;
}
#define GetFirstGuidHob(g) hob
#define GET_GUID_HOB_DATA_SIZE(h) size
#define GET_GUID_HOB_DATA(h) h
#define AsciiStrStr strstr
#define AsciiStrLen strlen
#define AsciiSPrint snprintf
struct Boot{char CommandLine[256];};
static void send(struct Boot *Args, unsigned *hob,unsigned size){
''' + darwin[a:b] + r'''
}
int main(void){
 for(fault=0;fault<5;fault++){reads=0;assert(capture()==(!fault));if(!fault)assert(reads==12);}
 struct Boot boot={"-v"};
 unsigned w[]={1,2,3,4,5,6};
 send(&boot,NULL,24);send(&boot,w,20);assert(!strcmp(boot.CommandLine,"-v"));
 send(&boot,w,24);send(&boot,w,24);
 assert(!strcmp(boot.CommandLine,"-v pre156a=0x1 pre156b=0x2 pre156c=0x3 pre156d=0x4 pre156e=0x5 pre156f=0x6"));
}
'''
exe='private/d156-work/pre156'
subprocess.run(['clang','-std=c11','-Wall','-Werror','-fsanitize=address,undefined','-x','c','-','-o',exe],input=code,text=True,check=True)
subprocess.run([exe],check=True)
print('D156 SEC and argument replay OK')
