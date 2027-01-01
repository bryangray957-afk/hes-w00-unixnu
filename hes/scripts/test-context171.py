from pathlib import Path
import subprocess
s=Path('private/silicium/Platforms/Honor/hesPkg/DarwinBoot/DarwinBoot.c').read_text()
ctx=Path('hes/scripts/sync171.inc').read_text()
assert ctx in s and 'HesContext168 (Page)' in s and 'return 0xC8;' in s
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
static unsigned syncs,stage,issue,delayUs,polls;
static void MicroSecondDelay(unsigned n){delayUs+=n;}
static unsigned extra,ctrl,glitch,stuck;
static unsigned writes,drop,loss;
static uint64_t regs[4];
static unsigned HesUsb135(void){return writes==(loss==5?10:loss)?0:0x4ffff;}
static unsigned MmioRead32(uintptr_t n){
 switch(n-0x15000000){
 case 0x28:return 0x5211;
 case 0x800:return 0x80000060;
 case 0x80c:return 0x40;
 case 0xc0c:return 0x20003;
 case 0x100c:return 0x100ff;
 case 0x180c:return 1;
 case 0x837f4:
  if(stage && issue==1 && syncs+1==stage && writes==(stage==1?4u:6u))return 1;
  if(stage && syncs==stage && issue==2)return ~0u;
  if(stage && syncs==stage && issue==3)return 1;
  if(stage && syncs==stage && issue==4 && polls++<15)return 1;
  return 0;
 case 0x83000:if(ctrl==0xe1 && glitch){--glitch;return 0xe0;}return ctrl;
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
 if(n==0x150837f0){
    assert(ctrl==0xe0 && regs[3] && v==~0u && syncs<2);
    ++syncs;return;
 }
 if(n==0x15083000){
    assert(regs[3]==0x8c0004000ULL && regs[1]==0x803518 && regs[2]==0xf404ff44);
    assert((writes==4 && v==0xe1) || ((writes==5 || writes==6) && v==0xe0));
    if(++writes!=drop && !(stuck && v==0xe0))ctrl=v;
    return;
 }
 assert(ctrl==0xe0);
 assert(n==0x15083010 || n==0x15083030 || n==0x15083038);
 if(n==0x15083010 && v==0x38011)v^=extra;
 if(++writes!=drop)regs[n==0x15083010?0:n==0x15083030?1:2]=v;
}
static void MmioWrite64(uintptr_t n,uint64_t v){
 assert(ctrl==0xe0 && n==0x15083020);
 if(v)assert((regs[0]==0x38011 || regs[0]==0x38071) && regs[1]==0x803518 && regs[2]==0xf404ff44);
 if(++writes!=drop)regs[3]=v;
}
'''+src+r'''
static void init(void){syncs=polls=delayUs=0;ctrl=0xe0;writes=0;memset(regs,0,sizeof(regs));regs[0]=0x60;}
int main(void){
 uint64_t page=0x8c0004000ULL;
 loss=99;
 for(drop=0;drop<=10;drop++){
  init();
  unsigned result=HesContext168(page);
  if(!drop)assert(result==0x88 && writes==10);
  else if(drop<5)assert(result==15+drop && writes==2*drop);
  else if(drop==5)assert(result==0x30 && writes==10 && ctrl==0xe0 && !regs[3]);
  else if(drop==6)assert(result==0x33 && ctrl==0xe0 && writes==11 && !regs[3]);
  else assert(result==0x20+10-drop && writes==drop);
  if(drop<5)assert(regs[0]==0x60 && !(regs[1]|regs[2]|regs[3]));
 }
 drop=0;
 extra=0x60;init();assert(HesContext168(page)==0x88 && mRead169==0x38071 && regs[0]==0x60 && writes==10);
 extra=0x80;init();assert(HesContext168(page)==16 && mRead169==0x38091 && regs[0]==0x60 && writes==2);
 for(unsigned bit=0;bit<32;bit++){
    extra=1u<<bit;init();
    assert(HesContext168(page)==16 && mRead169==(0x38011u^extra) && regs[0]==0x60 && writes==2);
 }
 extra=0;
 for(loss=0;loss<=10;loss++){
  init();
  if(loss==5)continue; // no callback between enable and immediate disable
  assert(HesContext168(page)!=0x88 && writes==loss && ctrl==0xe0);
 }
 loss=99;init();stuck=1;assert(HesContext168(page)==0x31 && ctrl==0xe1 && regs[3] && writes==7);stuck=0;
 loss=99;init();glitch=1;assert(HesContext168(page)==0x30 && ctrl==0xe0 && !regs[3]);
 for(stage=1;stage<=2;stage++)for(issue=1;issue<=4;issue++){
    init();
    unsigned result=HesContext168(page);
    assert(result==(issue==4?0x88:(stage==1?0x40:0x50)+issue));
    assert(syncs==(issue==4?2:stage-(issue==1)));
    assert(delayUs==(issue==3?1023:issue==4?1:0));
    assert(!regs[3] && regs[0]==0x60 && ctrl==0xe0);
 }
 init();assert(HesContext168(page+1)==2 && HesContext168(0xc0004000)==2 && !writes);
}
'''
exe='private/d171-work/test-context'
subprocess.run(['clang','-std=c11','-Wall','-Werror','-fsanitize=address,undefined','-x','c','-','-o',exe],input=code,text=True,check=True)
subprocess.run([exe],check=True)
print('D171 generated guard, register loss, restore and ownership tests OK')
