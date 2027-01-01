from pathlib import Path
import subprocess
src=Path('hes/scripts/high165.inc').read_text()
code=r'''
#include <stdint.h>
#include <assert.h>
#define STATIC static
#define UINT32 uint32_t
#define UINTN uintptr_t
#define VOID void
#define EFI_PHYSICAL_ADDRESS uint64_t
#define EFI_TPL unsigned
#define EFI_ERROR(x) (x)
enum {AllocateMaxAddress=1,EfiReservedMemoryType,TPL_HIGH_LEVEL};
static unsigned mEntry135=0x4ffff,mode,held,raised,flushed,freed;
static uint64_t addr;
static int HesIdle159(void){return mode!=9;}
static int allocate(unsigned a,unsigned b,unsigned n,uint64_t *p){
 assert(a==1 && b==2 && n==1 && *p==0x8ffffffffULL && !held);
 if(mode==1)return 1;
 held=1;*p=addr;return 0;
}
static int release(uint64_t p,unsigned n){
 assert(held && !raised && p==addr && n==1);
 if(mode==8)return 1;
 freed=1;held=0;return 0;
}
static unsigned raise(unsigned t){assert(flushed==2 && t==3);raised=1;return 0;}
static void restore(unsigned t){assert(!t && raised);raised=0;}
static struct Ops{
 int (*AllocatePages)(unsigned,unsigned,unsigned,uint64_t*);
 int (*FreePages)(uint64_t,unsigned);
 unsigned (*RaiseTPL)(unsigned);
 void (*RestoreTPL)(unsigned);
} ops={allocate,release,raise,restore},*gBS=&ops;
static void ZeroMem(void *p,unsigned n){assert(held && (uintptr_t)p==addr && n==4096);flushed=1;}
static void WriteBackDataCacheRange(void *p,unsigned n){assert(flushed==1 && (uintptr_t)p==addr && n==4096);flushed=2;}
static unsigned HesProbe159(uint64_t p){assert(held && raised && p==addr);return mode>=3 && mode<=6?mode:0x88;}
'''+src+r'''
int main(void){
 unsigned want[]={0x88,1,2,3,4,5,6,7,8,7};
 for(mode=0;mode<10;mode++){
  addr=mode==2?0xfff00000ULL:0x8fffff000ULL;
  held=flushed=freed=0;
  assert(HesHigh165(mode==7?0x206:0x280)==want[mode]);
  assert(!raised && held==(mode==4 || mode==5 || mode==8));
  assert(freed==(!mode || mode==2 || mode==3 || mode==6));
 }
}
'''
exe='private/d165-work/test-high165'
subprocess.run(['clang','-std=c11','-Wall','-Werror','-fsanitize=address,undefined','-x','c','-','-o',exe],input=code,text=True,check=True)
subprocess.run([exe],check=True)
print("D165 ten firmware allocation, rollback and retention cases passed")
