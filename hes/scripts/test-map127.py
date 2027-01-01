from pathlib import Path
import subprocess
prefix=Path('hes/scripts/test-map115.py').read_text().split("code = r'''")[1].split('int main(void)')[0]
code=prefix+r'''
#define EFI_MEMORY_RUNTIME (1ULL<<63)
#define EfiConventionalMemory 7
#include "free127.inc"
int main(void){
 EFI_MEMORY_DESCRIPTOR Map[2]={{.Type=7,.PhysicalStart=0xb8000000,.NumberOfPages=0x8000},
 {.Type=4,.PhysicalStart=0xc0000000,.NumberOfPages=16}};
 UINTN Bytes=sizeof(Map),Step=sizeof(Map[0]);
 UINT64 Address=0x800000000,WindowSize=65536,Q=0xc2300000;
 UINT32 Info127=0,Bounds127=0,Result=8;
 #include "report127.inc"
 assert(Info127==(0x40000000u|(1<<15)|(2048<<3)|7));
 assert(Bounds127==0x400007ff);
 Map[1].PhysicalStart=0xbd220000;
 #include "report127.inc"
 assert(Info127==(0x40000000u|(2<<15)|(2047<<3)|6));
 Map[0].Type=4;
 #include "report127.inc"
 assert(Info127==0x40000000);
 Map[0].Type=7;Map[0].PhysicalStart=0xbf510000;Map[0].NumberOfPages=16;
 #include "report127.inc"
 assert(Info127==(0x40000000u|(1<<15)|8));
 assert((Bounds127&2047)==0x751 && ((Bounds127>>11)&2047)==0x751);
 Q=0xbf510000;
 #include "report127.inc"
 assert(Info127==0x40000000);
 Map[0].Attribute=EFI_MEMORY_RUNTIME;
 assert(!Free127(Map,Bytes,Step,0x751));
}
'''
exe='private/d127-work/test-map127'
subprocess.run(['clang','-std=c11','-fsanitize=address,undefined','-Ihes/scripts','-x','c','-','-o',exe],input=code,text=True,check=True)
subprocess.run([exe],check=True)
