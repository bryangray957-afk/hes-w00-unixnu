from pathlib import Path
import subprocess
s=Path('private/silicium/Platforms/Honor/hesPkg/DarwinBoot/DarwinBoot.c').read_text()
ctx=Path('hes/scripts/context169.inc').read_text()
assert ctx in s and 'HesContext168 (Page)' in s and 'return 0xA8;' in s
src=s[s.index('STATIC BOOLEAN HesDetached168'):s.index('// Eight dedicated pages')]
code=r'''
#include <stdint.h>
#include <assert.h>
#include <string.h>
#define STATIC static
#define CONST const
#define BOOLEAN int
#define UINT64 uint64_t
#define UINT32 uint32_t
#define UINTN uintptr_t
#define VOID void
#define FALSE 0
#define TRUE 1
#define MAX_UINT32 UINT32_MAX
static unsigned extra;
static unsigned writes,drop,loss;
static uint64_t regs[4];
static unsigned HesUsb135(void){return writes==loss?0:0x4ffff;}
static unsigned MmioRead32(uintptr_t n){
 switch(n-0x15000000){
 case 0x28:return 0x5211;
 case 0x800:return 0x80000060;
 case 0x80c:return 0x40;
 case 0xc0c:return 0x20003;
 case 0x100c:return 0x100ff;
 case 0x180c:return 1;
 case 0x83000:return 0xe0;
 case 0x83010:return regs[0];
 case 0x83030:return regs[1];
 case 0x83038:return regs[2];
 case 0x83058:return 0x400;
 default:return 0;
 }
}
static uint64_t MmioRead64(uintptr_t n){
 assert(n==0x15083020 || n==0x15083028);return n==0x15083020?regs[3]:0;
}
static void MmioWrite32(uintptr_t n,uint32_t v){
 assert(n==0x15083010 || n==0x15083030 || n==0x15083038);
 if(n==0x15083010 && v==0x38011)v^=extra;
 if(++writes!=drop)regs[n==0x15083010?0:n==0x15083030?1:2]=v;
}
static void MmioWrite64(uintptr_t n,uint64_t v){
 assert(n==0x15083020);
 if(v)assert((regs[0]==0x38011 || regs[0]==0x38071) && regs[1]==0x803518 && regs[2]==0xf404ff44);
 if(++writes!=drop)regs[3]=v;
}
'''+src+r'''
static void init(void){writes=0;memset(regs,0,sizeof(regs));regs[0]=0x60;}
int main(void){
 uint64_t page=0x8c0004000ULL;
 loss=99;
 for(drop=0;drop<=8;drop++){
  init();
  unsigned result=HesContext168(page);
  if(!drop)assert(result==0x88 && writes==8);
  else if(drop<5)assert(result==15+drop && writes==2*drop);
  else assert(result==0x20+8-drop && writes==drop);
  if(drop<5)assert(regs[0]==0x60 && !(regs[1]|regs[2]|regs[3]));
 }
 drop=0;
 extra=0x60;init();assert(HesContext168(page)==0x88 && mRead169==0x38071 && regs[0]==0x60 && writes==8);
 extra=0x80;init();assert(HesContext168(page)==16 && mRead169==0x38091 && regs[0]==0x60 && writes==2);
 for(unsigned bit=0;bit<32;bit++){
    extra=1u<<bit;init();
    assert(HesContext168(page)==16 && mRead169==(0x38011u^extra) && regs[0]==0x60 && writes==2);
 }
 extra=0;
 for(loss=0;loss<=8;loss++){
  init();assert(HesContext168(page)!=0x88 && writes==loss);
 }
 init();assert(HesContext168(page+1)==2 && HesContext168(0xc0004000)==2 && !writes);
}
'''
exe='private/d169-work/test-context'
subprocess.run(['clang','-std=c11','-Wall','-Werror','-fsanitize=address,undefined','-x','c','-','-o',exe],input=code,text=True,check=True)
subprocess.run([exe],check=True)
print('D169 generated guard, register loss, restore and ownership tests OK')
