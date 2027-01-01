from pathlib import Path
import subprocess
src=Path("hes/scripts/retained183.inc").read_text()
assert "MmioWrite" not in src
code=r'''
#include <assert.h>
#include <stdint.h>
#define STATIC static
#define UINT32 uint32_t
#define UINT64 uint64_t
#define UINTN uintptr_t
#define CONST const
static unsigned mode,reads;
static unsigned MmioRead32(uintptr_t p){
    ++reads;
    switch(p){
    case 0x15080000:return mode==15?~0u:mode==16 && reads==9?1:0;
    case 0x15080030:return mode==17?~0u:mode==18 && reads==10?1:0;
    case 0x15082000:return 1;
    case 0x15082030:return 0x800080;
    case 0x15001000: return mode==2?0:mode==10 && reads==11?0x10001:0x10000;
    case 0x15001008: return 0x10000;
    case 0x15001800: return mode==11 && reads==12?3:mode==13?~0u:1;
    case 0x15001808: return mode==3?0:1;
    default: assert(0);
    }
}
static uint64_t MmioRead64(uintptr_t p){
    ++reads;
    switch(p){
    case 0x15080020:return mode==8 && reads==7?8192:mode==4 || mode==14?0:mode==6?3ULL<<48:4096;
    case 0x15080028:return mode==9 && reads==8?4096:mode==12?~0ULL:0;
    case 0x15082020:return mode==5?~0ULL:mode==14?0:8192;
    case 0x15082028:return mode==7?3ULL<<48:0;
    default:assert(0);
    }
}
''' + src + r'''
int main(void){
    unsigned expected[]={0,0x1000000,512,1024<<12,1,2<<12,128,256<<12,8,16,32,64,4,2048,0x1001,0,0,0,0};
    for(mode=0;mode<19;mode++){
        unsigned freed[]={0xfffffffa,~0u,mode==1?0:0x1ffff};
        reads=0;
        unsigned m=0;
        assert(HesRetained183(freed,&m)==expected[mode]);
        if(mode==14)assert(m==0x5487384d);
        if(mode>=15)assert(m&(1u<<((unsigned[]){7,9,8,10})[mode-15]));
        if(mode==1)assert(!reads);
    }
}
'''
exe='private/d183-work/test-retained'
subprocess.run(['xcrun','clang','-std=c11','-Wall','-Werror','-fsanitize=address,undefined','-x','c','-','-o',exe],input=code,text=True,check=True)
subprocess.run([exe],check=True)
print("D183 retained bank tests passed")
from uuid import UUID
out=Path('private/silicium/Build/hesPkg/DEBUG_CLANGPDB')
guid=UUID('d1834a21-1eeb-44be-9733-b48a264c1750').bytes_le
assert guid in (out/'FV/SILICIUM_UEFI.fd').read_bytes()[:1048576]
efi=(out/'AARCH64/hesPkg/DarwinBoot/DarwinBoot/OUTPUT/DarwinBoot.efi').read_bytes()
assert guid in efi and b' ret183=0x%x' in efi
print('D183 SEC and DarwinBoot linked')
