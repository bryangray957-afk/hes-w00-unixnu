from pathlib import Path
import subprocess
src=Path('hes/scripts/high167.inc').read_text()
assert 'AllocatePages' not in src and 'FreePages' not in src
src=src.replace('(volatile UINT64 *)(UINTN)Page','buf')
code=r'''
#include <stdint.h>
#include <assert.h>
#define STATIC static
#define BOOLEAN int
#define TRUE 1
#define FALSE 0
#include <string.h>
#define UINT32 uint32_t
#define UINT64 uint64_t
#define UINTN uintptr_t
#define VOID void
#define CONST const
#define EFI_TPL unsigned
enum {SIZE_32KB=32768,TPL_HIGH_LEVEL=31};
static unsigned mEntry135=0x4ffff,raised,flushed,mode;
static uint64_t buf[4096];
static int HesIdle159(void){return mode!=7;}
static unsigned raise(unsigned t){assert(t==31 && flushed);raised=1;return 4;}
static void restore(unsigned t){assert(raised && t==4);raised=0;}
static struct Ops{unsigned (*RaiseTPL)(unsigned);void (*RestoreTPL)(unsigned);} ops={raise,restore},*gBS=&ops;
static void WriteBackDataCacheRange(void *p,unsigned n){assert((uintptr_t)p==0x8c0000000ULL && n==32768);flushed++;if(mode==10 && flushed==1)buf[0]^=1;if(mode==12 && flushed==2)buf[4095]=1;}
static void ZeroMem(void *p,unsigned n){assert((uintptr_t)p==0x8c0000000ULL && n==32768);memset(buf,0,n);}
static unsigned HesProbe159(uint64_t p){assert(raised && p==0x8c0000000ULL);if(mode==11)buf[1537]^=1;return mode && mode<8?mode:0x88;}
'''+src+r'''
int main(void){
 uint64_t base=0x8c0000000ULL;
 assert(HesHigh167(0,base,32768,32768)==7);
 assert(HesHigh167(0x280,base,32767,32768)==1);
 assert(HesHigh167(0x280,base,32768,4096)==1);
 assert(HesHigh167(0x280,base+1,32768,32768)==1);
 assert(HesHigh167(0x280,base,~0ULL,32768)==1);
 assert(HesHigh167(0x280,0xb8000000,32768,32768)==2);
 buf[511]=1;assert(HesHigh167(0x280,base,32768,32768)==9);buf[511]=0;
 assert(!flushed);
 for(mode=0;mode<=7;mode++){
    flushed=0;memset(buf,0,sizeof(buf));
    assert(HesHigh167(0x280,base,32768,32768)==(mode?mode:0x98));
    assert(!raised && flushed==(!mode?2:mode!=7));
 }
 for(mode=10;mode<=12;mode++){
    flushed=0;memset(buf,0,sizeof(buf));
    assert(HesHigh167(0x280,base,32768,32768)==mode);
 }
 mode=3;memset(buf,0,sizeof(buf));
 assert(HesHigh167(0x280,base,32768,32768)==3);
 for(unsigned i=0;i<4096;i++){
   buf[i]^=1;assert(!HesVerify167(buf,base));buf[i]^=1;
 }
 assert(HesVerify167(buf,base));
}
'''
exe='private/d167-work/test-high167'
subprocess.run(['clang','-std=c11','-Wall','-Werror','-fsanitize=address,undefined','-x','c','-','-o',exe],input=code,text=True,check=True)
subprocess.run([exe],check=True)
print('D167 bounds, dirty page, high PA, TPL restore OK')
