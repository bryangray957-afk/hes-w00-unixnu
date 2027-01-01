"""Verify the dirty-line proof with the production admission and slot ownership."""
from pathlib import Path
import subprocess
import tempfile

root=Path(__file__).resolve().parent
source=(root.parent/'display/canoe_root.inc').read_text()
source=source[:source.index('// Private verified-root pool.')]+source[source.index('static void hesRootInvalidate'):]
source=source.replace('__asm__ volatile("dsb sy" ::: "memory");','fence();')
source=source.replace('__asm__ volatile("dc ivac, %0"::"r"(p+i):"memory");','invalidate(p+i);')
assert '__asm__' not in source
code=r'''
#include "canoe_pool.h"
#include <cassert>
#include <cstdio>
#include <cstring>
using namespace hesufs;
using R=RootRead;
struct {bool ready=true;uint8_t *va[R::count]{};} hesRootMemory;
struct {bool attached(){return true;}} hesUfsDomain;
struct {unsigned stride=64;} diskIO;
struct {
    CanoePool pool{};
    bool waiting=false,joined=false,running=false,acceptPeer=false;
    int gate,worker;
    void launchPeer(){assert(false);}
} dispatchIO;
alignas(4096) uint8_t backing[4096],ref[4096],lines[4096];
unsigned tries,locked,invalid,mode,emitted;
void IOLockLock(int){assert(!locked);locked=1;}
void IOLockUnlock(int){assert(locked);locked=0;}
void IOLockWakeup(int,bool *,bool){assert(false);}
void thread_call_enter(int){assert(locked);}
void fence(){}
void invalidate(uintptr_t a){
    auto k=a-(uintptr_t)lines;
    assert(k<4096 && !(k&63));++invalid;
    memcpy(lines+k,backing+k,64);
}
void hes_record(const char *s){assert(!locked && !strncmp(s,"MARK ROOT SNOOP ",16));++emitted;}
extern "C" void hesWideRelease(unsigned tag){
    assert(!locked && invalid==tries*64);
    dispatchIO.pool.release(tag);
}
bool hesWaitSlot(unsigned tag,bool direct){
    auto &p=dispatchIO.pool;
    assert(!locked && direct && tag==p.take() && p.rootUsed==1 && p.job[tag].pages==1);
    assert(p.job[tag].lba==57510656 && p.job[tag].rootMask==1);
    constexpr unsigned masks[]={0x5a,0xa5,0x3c};
    for(unsigned i=0;i<4096;i++)assert(lines[i]==(ref[i]^masks[tries]));
    ++tries;
    if(mode==5){p.finish(tag,p.slots,false);return false;}
    memcpy(backing,ref,4096);
    if(mode!=tries)memcpy(lines,ref,4096);
    if(mode==4)backing[819]^=1;
    p.finish(tag,p.slots,true);return true;
}
''' + source + r'''
int main(){
    hesRootMemory.va[0]=lines;
    for(unsigned i=0;i<4096;i++)ref[i]=uint8_t(i*5);
    for(mode=0;mode<7;mode++){
        dispatchIO.pool=CanoePool{};
        if(mode==6)dispatchIO.pool.rootUsed=R::all;
        hesRootSnoop={}; tries=invalid=emitted=0;
        hesRootProof(1,ref);hesRootProof(61774592,ref);hesRootProof(57510656,nullptr);
        assert(!tries && !emitted && hesRootSnoop.mode()==RootSnoop::Cold);
        hesRootProof(57510656,ref);hesRootProof(57510656,ref);
        assert(emitted==1 && !locked && !dispatchIO.pool.n);
        assert(tries==(mode==0?3:mode==6?0:mode<4?mode:1));
        assert(hesRootSnoop.mode()==(mode?RootSnoop::Explicit:RootSnoop::Coherent));
        if(mode==5){assert(dispatchIO.pool.failed && dispatchIO.pool.rootUsed==1);continue;}
        if(mode==6){assert(dispatchIO.pool.rootUsed==R::all);continue;}
        assert(!dispatchIO.pool.rootUsed && invalid==tries*64);
        if(!mode){
            R::Scratch work{};work.va[0]=lines;lines[0]^=1;
            hesRootRecover(&work,1);
            assert(!memcmp(lines,ref,4096) && emitted==2);
            assert(hesRootSnoop.mode()==RootSnoop::Explicit);
            hesRootProof(57510656,ref);
            assert(tries==3 && emitted==2);
        }
    }
    puts("HES root: three cached trials, invalidation, stale data, saturation and failed completion OK");
}
'''
with tempfile.TemporaryDirectory() as tmp:
    exe=Path(tmp)/'test'
    subprocess.run(['xcrun','clang++','-std=c++17','-Wall','-Werror','-O1','-I',root,'-DHES_ROOT_STAGE',
                    '-fsanitize=address,undefined','-fno-sanitize-recover=all','-x','c++','-','-o',exe],
                   input=code,text=True,check=True)
    subprocess.run([exe],check=True)
