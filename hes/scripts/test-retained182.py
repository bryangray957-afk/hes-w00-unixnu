from pathlib import Path
import subprocess
src=Path("hes/scripts/retained182.inc").read_text()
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
    case 0x15001000: return mode==2?0:mode==10 && reads==7?0x10001:0x10000;
    case 0x15001008: return 0x10000;
    case 0x15001800: return mode==11 && reads==8?3:mode==13?~0u:1;
    case 0x15001808: return mode==3?0:1;
    default: assert(0);
    }
}
static uint64_t MmioRead64(uintptr_t p){
    ++reads;
    switch(p){
    case 0x15080020:return mode==8 && reads==5?8192:mode==4 || mode==14?0:mode==6?3ULL<<48:4096;
    case 0x15080028:return mode==9 && reads==6?4096:mode==12?~0ULL:0;
    case 0x15082020:return mode==5?~0ULL:mode==14?0:8192;
    case 0x15082028:return mode==7?3ULL<<48:0;
    default:assert(0);
    }
}
''' + src + r'''
int main(void){
    unsigned expected[]={0,0x1000000,512,1024<<12,1,2<<12,128,256<<12,8,16,32,64,4,2048,0x1001};
    for(mode=0;mode<15;mode++){
        unsigned freed[]={0xfffffffa,~0u,mode==1?0:0x1ffff};
        reads=0;
        assert(HesRetained182(freed)==expected[mode]);
        if(mode==1)assert(!reads);
    }
}
'''
exe='private/d182-work/test-retained'
subprocess.run(['xcrun','clang','-std=c11','-Wall','-Werror','-fsanitize=address,undefined','-x','c','-','-o',exe],input=code,text=True,check=True)
subprocess.run([exe],check=True)
print("D182 retained bank tests passed")
from uuid import UUID
out=Path('private/silicium/Build/hesPkg/DEBUG_CLANGPDB')
guid=UUID('d1824a21-1eeb-44be-9733-b48a264c1750').bytes_le
assert guid in (out/'FV/SILICIUM_UEFI.fd').read_bytes()[:1048576]
efi=(out/'AARCH64/hesPkg/DarwinBoot/DarwinBoot/OUTPUT/DarwinBoot.efi').read_bytes()
assert guid in efi and b' ret182=0x%x' in efi
print('D182 SEC and DarwinBoot linked')
