import subprocess, tempfile
from pathlib import Path
source=r'''
#include <stdint.h>
#include <cassert>
using IOReturn=int;
constexpr int kIOReturnSuccess=0;
#include "hes/usb/prepare216.h"
unsigned cfg=0xa003, calls, masks;
bool fail, fire, maskFail;
extern "C" int armcpu_spi_attach(uint32_t n,bool edge,void(*handler)(void*),void* arg,uint32_t* out,uint64_t*){
    assert(n==165 && !edge);
    ++calls;
    *out=cfg;
    if(fire)handler(arg);
    return fail;
}
extern "C" int armcpu_spi_mask(uint32_t n,bool mask){
    assert(n==165 && mask);
    ++masks;
    return maskFail;
}
int main(){
    using hes216::prepare;
    uint32_t r[457]={};
    assert(prepare(nullptr)==32 && prepare(r)==32);
    r[72]=0x33313130; r[80]=0x4020400a;
    assert(prepare(r)==32 && !calls);
    r[451]=1u<<22;
    fail=true; assert(prepare(r)==33 && !masks);
    fail=false; assert(prepare(r)==47 && masks==1);
    maskFail=true; assert(prepare(r)==43);
    maskFail=false; cfg=0xa007; assert(prepare(r)==39);
    cfg=0xa003; fire=true; assert(prepare(r)==63 && masks==5);
}
'''
with tempfile.TemporaryDirectory() as d:
    exe=Path(d)/'irq'
    subprocess.run(['xcrun','clang++','-std=c++17','-x','c++','-I.', '-', '-o',exe],input=source,text=True,check=True,cwd=Path(__file__).resolve().parents[2])
    subprocess.run([exe],check=True)
print('D241 IRQ checks passed')
src=Path('hes/usb/HesDwc3_241.cpp').read_text()
test=r'''
#include <cassert>
#include <cstdint>
#include <atomic>
#include <thread>
using IOReturn=int;
struct IOService{};
using IOInterruptHandler=void(*)(void*,void*,IOService*,int);
enum{kIOReturnSuccess,kIOReturnBadArgument,kIOReturnBusy,kIOReturnNoInterrupt};
void IODelay(int){std::this_thread::yield();}
bool fail=false;
extern "C" int armcpu_spi_mask(uint32_t n,bool){assert(n==165);return fail;}
extern "C" int armcpu_spi_share(uint32_t n,void(*)(void*),void*){assert(n==165);return 0;}
void hes_mark225(unsigned){}
''' + src[src.index('static unsigned irqFlags241'):src.index('extern "C" void hes_mark225')] + r'''
struct Controller{
 int getInterruptType(IOService *n,int s,int*){return !n||s;}
''' + src[src.index('    IOReturn registerInterrupt'):src.index('    IOReturn causeInterrupt')].replace(' override','')+r'''
};
IOService nub,other;
int target,ref;
std::atomic<int> calls{0};
std::atomic<bool> hold{false};
void cb(void*t,void*r,IOService*n,int s){
 assert(t==&target && r==&ref && n==&nub && !s);
 ++calls;
 while(hold)std::this_thread::yield();
}
int main(){
 Controller c;
 uint32_t page[1024]={};
 assert(snapshot241(12)==0);
 irqRegs241=page;page[193]=0xffff;assert(snapshot241(12)==2048);
 for(unsigned i=0;i<4;i++){
   page[258]=0x80000000|((i&1)?4096:0);
   page[456]=(i&2)?3:1;
   for(unsigned shift:{12u,14u})assert(snapshot241(shift)==(2048u|(i<<shift)));
 }
 assert(hes_detail241()==0xc20c2);
 page[256]=1;page[449]=0xc0000000;page[450]=1;page[451]=1<<22;page[515]=15<<12;
 snapshot241(12);snapshot241(14);assert(hes_detail241()==0xffffff);
 irqRegs241=nullptr;
 auto reg=[&](){return c.registerInterrupt(&nub,0,&target,cb,&ref);};
 fail=true;assert(reg());fail=false;
 assert(!reg() && reg()==kIOReturnBusy);
 assert(c.enableInterrupt(&other,0));
 dispatch241(nullptr);assert(!calls);
 assert(!c.enableInterrupt(&nub,0));dispatch241(nullptr);dispatch241(nullptr);assert(calls==1);
 assert(!c.enableInterrupt(&nub,0));assert(!c.disableInterrupt(&nub,0));
 dispatch241(nullptr);assert(calls==1);
 assert(!c.enableInterrupt(&nub,0));hold=true;
 std::thread irq(dispatch241,nullptr);
 while(calls<2)std::this_thread::yield();
 std::thread remove([&](){assert(!c.unregisterInterrupt(&nub,0));});
 while(owns241(&nub,0))std::this_thread::yield();
 hold=false;irq.join();remove.join();
 dispatch241(nullptr);assert(calls==2 && !handler241);
 assert(!reg());assert(!c.unregisterInterrupt(&nub,0));
}
'''
with tempfile.TemporaryDirectory() as d:
    subprocess.run(['xcrun','clang++','-std=c++17','-fsanitize=address,undefined','-x','c++','-','-o',d+'/irq'],input=test,text=True,check=True)
    subprocess.run([d+'/irq'],check=True,timeout=8)
print('D241 IRQ lifecycle and concurrent teardown passed')
