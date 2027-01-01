from pathlib import Path
import subprocess
src=Path('hes/scripts/cb159.inc').read_text()
assert src.count("MmioWrite64 (T,")==2 and "MmioWrite32" not in src
code=r'''
#include <assert.h>
#include <stdint.h>
#define STATIC static
#define VOID void
#define UINTN uintptr_t
#define BOOLEAN int
#define CONST const
#define FALSE 0
#define MAX_UINT32 UINT32_MAX
#define UINT32 uint32_t
#define UINT64 uint64_t
static unsigned mode,writes;
static uint64_t reg;
static unsigned HesUsb135(void){return mode==1?0x80303:0x4ffff;}
static unsigned MmioRead32(uintptr_t n){
 switch(n-0x15000000){
 case 0x28:return 0x5211;
 case 0x800:return 0x80000060;
 case 0x80c:return 0x40;
 case 0xc0c:return 0x20003;
 case 0x100c:return 0x100ff;
 case 0x180c:return 1;
 case 0x83000:return mode==2 || (mode==6 && writes)?0xe1:0xe0;
 case 0x83010:return 0x60;
 case 0x83058:return 0x400;
 case 0x810:return mode==3?0x80000042:0;
 case 0xc10:return 3;
 default:return 0;
 }
}
static uint64_t MmioRead64(uintptr_t addr){
 assert(addr==0x15083020 || addr==0x15083028);
 return addr==0x15083020?reg:0;
}
static void MmioWrite64(uintptr_t addr,uint64_t value){
 assert(addr==0x15083020 && writes<2);
 if(writes++)assert(!value);
 if(!value && mode==5)return;
 reg=mode==4?(uint32_t)value:value;
}
'''+src+r'''
int main(void){
 for(mode=0;mode<8;mode++){
   writes=0;reg=mode==7?1:0;
   unsigned expected[]={0x88,3,3,3,6,5,4,3};
   unsigned n[]={2,0,0,0,2,2,1,0};
   assert(HesProbe159(0x8abc00000ULL)==expected[mode] && writes==n[mode]);
 }
 writes=0;mode=0;reg=0;
 assert(HesProbe159(0xabc00000)==0x80 && !reg && writes==2);
 assert(HesProbe159(0xabc00001)==2 && HesProbe159(1ULL<<36)==2 && writes==2);
}
'''
exe='private/d159-work/test-cb159'
subprocess.run(['clang','-std=c11','-Wall','-Werror','-fsanitize=address,undefined','-x','c','-','-o',exe],input=code,text=True,check=True)
subprocess.run([exe],check=True)
print('CB3 detached register test OK')
