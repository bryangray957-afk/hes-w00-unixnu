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
print('D243 IRQ checks passed')
src=Path('hes/usb/HesDwc3_243.cpp').read_text()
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
unsigned nativeState=1;
extern "C" unsigned hes_native225(){return nativeState;}
void hes_mark225(unsigned){}
std::atomic<unsigned> marks{0};
void hes_checkpoint243(unsigned n){assert(n>=32 && n<=38);marks.fetch_or(1u<<(n-32));}
unsigned events=28,live[6],writes=0,reReg=0;
std::atomic<unsigned> irqMarks{0};
void hes_irq_live243(unsigned code){
 assert(code>=1 && code<=12);
 assert(!(irqMarks.fetch_or(1u<<code)&(1u<<code)));
}

unsigned hes_event_bits243(){return events;}
void hes_live243(unsigned i,unsigned v){
 if(i==12){reReg=v;return;}
 if(i>=8 && i<12){live[i-6]=v;return;}
 assert(i==6+writes && i<8);live[writes++]=v;
}
void hes_event_target243(void *t){assert(t);}
''' + src[src.index('static unsigned irqFlags243'):src.index('extern "C" void hes_mark225')] + r'''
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
 assert(snapshot243(12)==0);
 irqRegs243=page;page[193]=0xffff;assert(snapshot243(12)==2048);
 for(unsigned i=0;i<4;i++){
   page[258]=0x80000000|((i&1)?4096:0);
   page[456]=(i&2)?3:1;
   for(unsigned shift:{12u,14u})assert(snapshot243(shift)==(2048u|(i<<shift)));
 }
 assert(hes_detail243()==0xc20c2);
 page[256]=1;page[449]=0xc0000000;page[450]=1;page[451]=1<<22;page[515]=15<<12;
 snapshot243(12);snapshot243(14);assert(hes_detail243()==0xffffff);
 page[68]=2048;page[519]=1024;page[515]=0xf40f;baseline243(page);assert(hes_base243()==63);
 page[515]=0;snapshot243(12);assert(hes_base243()==(63|(62<<6)));
 page[519]=page[68]=page[449]=0;snapshot243(14);assert(hes_base243()==(63|(62<<6)|(48<<12)));
 irqRegs243=nullptr;
 auto reg=[&](){return c.registerInterrupt(&nub,0,&target,cb,&ref);};
 fail=true;assert(reg());assert(marks==1);fail=false;
 assert(!hes_power_begin243(0));
 assert(hes_power_begin243(4));
 hes_pm_update243(2);
 assert(!reg() && reg()==kIOReturnBusy);
 assert(hes_pm_pair243()==2);
 hes_pm_update243(4);
 assert(c.enableInterrupt(&other,0));
 dispatch243(nullptr);assert(!calls);
 assert(!c.enableInterrupt(&nub,0));dispatch243(nullptr);dispatch243(nullptr);assert(calls==1);
 assert(!c.enableInterrupt(&nub,0));assert(!c.disableInterrupt(&nub,0));
 dispatch243(nullptr);assert(calls==1);
 assert(!c.enableInterrupt(&nub,0));hold=true;
 std::thread irq(dispatch243,nullptr);
 while(calls<2)std::this_thread::yield();
 std::thread remove([&](){assert(!c.unregisterInterrupt(&nub,0));});
 while(owns243(&nub,0))std::this_thread::yield();
 hold=false;irq.join();remove.join();
 dispatch243(nullptr);assert(calls==2 && !handler243);
 assert(hes_removal243()==1 && marks==0x4f);
 assert(writes==2 && live[0]==0x042f && live[1]==0xe064);
 events=3;
 assert(hes_first_power243()==0x64);
 hes_power_end243(0);
 assert(hes_first_power243()==0x6c);
 assert(!hes_first_removal243());
 assert(irqMarks==(1u<<7));
 nativeState=7;
 hes_phase243(4);
 assert(!reg());assert(!c.unregisterInterrupt(&nub,0));
 assert(hes_removal243()==3 && hes_first_removal243()==4);
 hes_phase243(9);
 assert(!reg());assert(!c.unregisterInterrupt(&nub,0));
 assert(hes_first_removal243()==4);
 assert(writes==2 && live[0]==0x042f && live[1]==0xe064);
 assert(hes_pm_pair243()==0x42);
 assert(hes_first_power243()==0x6c);
 assert(!hes_power_begin243(0) && hes_first_power243()==0x16c);
 firstPower243=0;
 assert(hes_power_begin243(8) && !hes_power_begin243(3));
 powerEvent243(4);powerEvent243(4);
 hes_power_end243(-1);
 assert(hes_first_power243()==0xedf);
 // After initial removal: distinct rejected, failed and successful paths.
 assert(irqMarks==((1u<<7)|(1u<<1)|(1u<<2)|(1u<<11)));
 irqRegs243=page;page[256]=1;page[258]=0x80001000;page[449]=0;page[450]=1;
 page[451]=1<<22;page[456]=3;page[515]=0;
 assert(!reg() && reReg==0x30e7);
 assert(c.enableInterrupt(&other,0));
 assert((irqMarks&0x18)==0x18);
 fail=true;assert(c.enableInterrupt(&nub,0));fail=false;
 assert((irqMarks&0x60)==0x40);
 dispatch243(nullptr);assert((irqMarks&0x380)==0x80);
 assert(!c.enableInterrupt(&nub,0));assert(irqMarks&32 && !readers243);
 hold=true;std::thread again(dispatch243,nullptr);
 while(calls<3)std::this_thread::yield();
 assert((irqMarks&0x380)==0x180);
 hold=false;again.join();
 assert((irqMarks&0x380)==0x380);
 assert(!c.enableInterrupt(&nub,0));assert(!c.disableInterrupt(&nub,0));
 assert(!c.unregisterInterrupt(&nub,0));assert(irqMarks==0x1ffe);
 assert(!readers243);
 // Independent cold starts. No enabled/entered/returned/disabled history.
 for(unsigned phase=0;phase<=9;++phase)for(unsigned source=0;source<128;++source){
   writes=removal243=firstRemoval243=firstPower243=pmPair243=irqFlags243=0;
   irqRegs243=page;
   page[256]=1;page[257]=0;page[258]=0x80001000;page[450]=0x1277;
   page[449]=0;page[451]=1<<22;page[456]=0;page[515]=0;
   events=source;hes_phase243(phase);hes_pm_update243(2);
   assert(hes_power_begin243(4));
   assert(!reg() && writes==0);
   assert(c.unregisterInterrupt(&other,0) && writes==0);
   page[456]=3;page[515]=5<<12;
   assert(!c.unregisterInterrupt(&nub,0));
   assert(writes==2 && live[0]==((phase<<12)|0x220) && live[1]==(((source&31)<<11)|0x64));
 }
}
'''
with tempfile.TemporaryDirectory() as d:
    subprocess.run(['xcrun','clang++','-std=c++17','-fsanitize=address,undefined','-x','c++','-','-o',d+'/irq'],input=test,text=True,check=True)
    subprocess.run([d+'/irq'],check=True,timeout=8)
print('D243 IRQ lifecycle and concurrent teardown passed')
