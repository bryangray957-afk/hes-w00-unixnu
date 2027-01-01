from pathlib import Path
import subprocess
s=Path('private/silicium/Platforms/Honor/hesPkg/DarwinBoot/DarwinBoot.c').read_text()
start=s.index('PlaceImage (\n')
body=s[s.index('{',start):s.index('\n}',start)+2]
assert 'Layout->Used += SIZE_32KB;' in body
assert 'Args->TopOfKernelData = Address + Used;' in s
assert s.index('ZeroMem ((VOID *)(UINTN)Address, (UINTN)Used);') < s.index('HesHigh167 (W[0]') < s.index('Status = gBS->ExitBootServices')
assert 'HesHigh165 (' not in s
code=r'''
#include <stdint.h>
#define SIZE_32KB 32768
#include <assert.h>
#define ALIGN_VALUE(x,y) (((x)+(y)-1)&~((uint64_t)(y)-1))
#define MAX_UINT64 UINT64_MAX
enum {SIZE_16KB=16384, EFI_PAGE_SIZE=4096};
typedef struct {uint64_t End,Base;} K;
typedef struct {uint64_t Args,Tree,Ramdisk,TrustCache,Addon,Policy,Used;} L;
static void place(uint64_t Address,K *Kernel,unsigned TreeSize,unsigned RamdiskBytes,
 unsigned TrustCacheSize,unsigned AddonSize,unsigned PolicySize,L *Layout)
'''+body+r'''
int main(void){
 for(unsigned i=0;i<4096;i++){
    K k={0xa000000+(i<<12),0};L l;
    uint64_t base=0x8c0000000ULL+((i%4)*4096);
    unsigned n=i*31,rd=i*4096;
    place(base,&k,n,rd,n,n,n,&l);
    uint64_t page=base+l.Used-SIZE_32KB;
    assert(l.Args>=base+k.End && l.Tree>=l.Args+4096 && l.Ramdisk>=l.Tree+n);
    assert(l.TrustCache>=l.Ramdisk+rd && l.Addon>=l.TrustCache+n && l.Policy>=l.Addon+n);
    assert(page>=l.Policy+n && !(page&16383) && page+32768<=base+l.Used);
 }
}
'''
exe='private/d167-work/layout'
subprocess.run(['clang','-std=c11','-Wall','-Werror','-fsanitize=undefined','-x','c','-','-o',exe],input=code,text=True,check=True)
subprocess.run([exe],check=True)
print('D167 generated DarwinBoot layout: 4096 combinations passed')
