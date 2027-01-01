from pathlib import Path
import subprocess
src=Path('hes/scripts/high167.inc').read_text().replace('(volatile UINT64 *)(UINTN)Page','buf')
code=r'''
#include "hes/ufs/tables.h"
#include <cassert>
#include <cstring>
#define STATIC static
#define UINT32 uint32_t
#define UINT64 uint64_t
#define UINTN uintptr_t
#define VOID void
#define CONST const
#define BOOLEAN bool
#define TRUE true
#define FALSE false
#define EFI_TPL unsigned
enum {SIZE_32KB=32768,TPL_HIGH_LEVEL=31};
static unsigned mEntry135=0x4ffff;
alignas(4096) static uint64_t buf[4096], reference[4][512];
static bool HesIdle159(){return true;}
static struct Ops{
 unsigned RaiseTPL(unsigned){return 0;}
 void RestoreTPL(unsigned){}
} ops,*gBS=&ops;
static void WriteBackDataCacheRange(void *,unsigned){}
static void ZeroMem(void *,unsigned n){memset(buf,0,n);}
static unsigned HesProbe159(uint64_t p){
    hesufs::Tables t;
    memset(reference,0,sizeof(reference));
    hesufs::Tables::Page pool[4]{};
    for(unsigned i=0;i<4;i++)pool[i]={reference[i],p+i*4096};
    assert(t.build(pool,4,40,36,0xa0000000));
    for(unsigned i=0;i<2;i++)assert(t.mapCoherentRW(0xa0000000+i*4096,p+16384+i*4096));
    assert(!memcmp(reference,buf,sizeof(reference)));
    return 0x88;
}
'''+src+r'''
int main(){
 for(unsigned i=0;i<256;i++){
    uint64_t p=0x800000000ULL+(0xffff8000ULL*i/255 & ~0x3fffULL);
    assert(HesHigh167(0x280,p,32768,32768)==0x98);
    for(auto w:buf)assert(!w);
 }
}
'''
exe='private/d167-work/cross'
subprocess.run(['clang++','-std=c++17','-Wall','-Werror','-fsanitize=address,undefined','-x','c++','-','-o',exe],input=code,text=True,check=True)
subprocess.run([exe],check=True)
print('D167 firmware vs XNU: 256 roots x 2048 entries OK')
