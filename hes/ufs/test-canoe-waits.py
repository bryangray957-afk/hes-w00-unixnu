"""Exercise the two real completion wait paths with a controlled clock and IRQ."""
import os
from pathlib import Path
from tempfile import TemporaryDirectory
import subprocess
here=Path(__file__).resolve().parent
source=(here.parent/'display/canoe_io.inc').read_text()
q=source[source.index('    void cqPause('):source.index('    static void notify(')]
single=source[source.index('    void wait(unsigned attempt'):source.index('    bool disarm(')]
usb=(here.parent/'usb/cb3_243.h').read_text()
slots=usb[usb.index('                    }else if(!panicking && (delivered&127)==116){'):
          usb.index('                    }else if(!panicking && (delivered&127)==52){')]
code=r'''
#include "canoe_latency.h"
#include <cassert>
#include <cstdio>
struct Lock {bool held=false;};
constexpr int THREAD_UNINT=0;
unsigned spin=0,slept=0;
bool interrupt=false;
bool canBlock=true;
unsigned pending=0,sampled=0;
int hesCqCanSleep(){return canBlock;}
const unsigned *hesCqAst(){assert(canBlock);++sampled;return &pending;}
uint64_t now=0;
uint64_t hesDeviceClock(){return now++;}
void IODelay(unsigned us){spin+=us;now+=960;} // Simulate a 50 us timer wake.
void clock_interval_to_deadline(unsigned n,unsigned scale,uint64_t *p){assert(scale==1000);*p=n;}
void IOLockLock(Lock *p){assert(!p->held);p->held=true;}
void IOLockUnlock(Lock *p){assert(p->held);p->held=false;}
void IOLockSleepDeadline(Lock *p,unsigned *key,uint64_t end,int){
    assert(p->held);
    slept+=unsigned(end);
    if(interrupt)++*key;
}
struct Mock{
    struct Engine {unsigned op(unsigned q){return q*256;} unsigned event=1;}engine;
    struct Disk {unsigned shorts=0;void wait(){slept+=1000;}}diskIO;
    Lock lock,*signal=&lock;
    unsigned queueTimeouts[2]{},queueIrqs[2]{},irqs=0,observed=0,misses=0,tail=0;
    bool queueSleeping[2]{};
    bool interrupts=true;
    hesufs::CanoeLatency latency;
    unsigned rd(unsigned off){return off==0x20?1:tail;}
''' + q + single + r'''
};
void checkSlot(Mock &canoeIO,unsigned delivered,bool panicking){
    uint32_t live[10]={0xda000243,delivered,99};
    if(false){
''' + slots + r'''
    }
    assert(live[1]==delivered && live[2]==99);
    if(!panicking && (delivered&127)==116){
        assert(live[0]==0xf2000243);
        return;
    }
#ifdef HES_CQ_WAIT
    if(!panicking && (delivered&127)==117 && canoeIO.latency.hz){
        assert(live[0]==0xe1000243 && live[3]==HES_CQ_WAIT && live[4]==19200000);
        assert(live[5]==32 && live[6]==116 && live[9]==0);
        assert(live[7]==(HES_CQ_WAIT==2?116u:1601u));
        assert(live[8]==(HES_CQ_WAIT==2?0u:32u));
        return;
    }
#endif
    assert(live[0]==0xda000243);
}
int main(){
    Mock s;
    checkSlot(s,117,false);
#ifdef HES_CQ_WAIT
    s.latency.hz=19200000;
    constexpr unsigned spent=HES_CQ_WAIT==2?0:116;
#else
    constexpr unsigned spent=116;
#endif
    for(unsigned i=0;i<32;i++)s.waitQueue(1,0,i,true);
    assert(!slept && spin==spent);
    for(unsigned i=0;i<256;++i){checkSlot(s,i,true);checkSlot(s,i,false);}
    s.waitQueue(1,0,32,true);
    assert(slept==44 && !s.latency.stats[s.latency.irqSleeps]);
    s.tail=32;
    s.waitQueue(1,0,4,false);
    assert(slept==44 && !s.lock.held);
    s.tail=0;
    interrupt=true;
    s.waitQueue(1,0,4,false);
    assert(slept==88 && s.queueIrqs[1]==1 && !s.queueSleeping[1]);
    s.wait(4,false);
    assert(slept==132 && s.observed==1);
    interrupt=false;
    s.wait(4,false);
    assert(!s.misses && slept==176);
    s.wait(64,false);
    assert(s.misses==1 && slept==1176);
    s.signal=nullptr;
    s.wait(32,true);
    assert(spin==spent+44 && !s.lock.held);
#ifdef HES_CQ_WAIT
    assert(s.latency.timed==32);
    s.wait(0,false);
    assert(s.latency.timed==33 && s.latency.requested==117);
    unsigned reads=0,delays=0;
    auto stopped=[&](){++reads;return 3ull;};
    auto fallback=[&](unsigned us){assert(us==4);++delays;};
    s.latency.pause(4,stopped,fallback);
    assert(reads==(HES_CQ_WAIT==2?514u:2u) && delays==1);
    s.latency.hz=24000000;
    reads=0;
    s.latency.pause(4,stopped,fallback);
    assert(reads==2 && delays==2 && s.latency.fallbacks==(HES_CQ_WAIT==2?2u:0u));
    s.latency.hz=19200000;
    reads=0;
    s.latency.pause(4,[&](){return ++reads==1?100ull:1ull;},fallback);
    assert(s.latency.timed==35 && delays==3);
    printf("CQ mode %u counters, USB slot, panic priority and clock fallback OK\n",HES_CQ_WAIT);
#endif
    // Deep-queue cutoff: sleeps for the completion interrupt from the first
    // check once six or more commands are in flight; low depth and polled
    // waits keep the short checks.
    s.signal=&s.lock;s.tail=0;s.lock.held=false;
    unsigned short0=s.latency.stats[s.latency.shortChecks];
    unsigned dead0=s.latency.stats[s.latency.deadlines];
    unsigned slept0=slept;
    s.waitQueue(1,0,0,false,6);
    assert(slept==slept0+44 && s.latency.stats[s.latency.deadlines]==dead0+1 &&
           s.latency.stats[s.latency.shortChecks]==short0 && !s.lock.held);
    s.wait(0,false,6);
    assert(slept==slept0+88 && s.latency.stats[s.latency.deadlines]==dead0+2);
    unsigned slept1=slept;
    s.waitQueue(1,0,0,false,5);
    assert(slept==slept1 && s.latency.stats[s.latency.shortChecks]==short0+1 &&
           s.latency.stats[s.latency.deadlines]==dead0+2);
    s.waitQueue(1,0,0,true,6);
    assert(slept==slept1 && s.latency.stats[s.latency.shortChecks]==short0+2 &&
           s.latency.stats[s.latency.deadlines]==dead0+2);
#if defined(HES_CQ_WAIT) && HES_CQ_WAIT==3
    unsigned checks=0;
    for(unsigned f=0;f<16;++f)for(unsigned ast=0;ast<16;++ast)
    for(unsigned depth=1;depth<=16;++depth)for(unsigned k=0;k<66;++k){
        canBlock=f&1;pending=ast;
        bool routed=f&2,hasSignal=f&4,poll=f&8;
        const bool irq=routed && !poll;
        const bool shortIrq=canBlock && hasSignal && irq && depth<6 && k<2;
        sampled=0;
        auto plan=Mock::cqPlan(k,irq,depth,hasSignal);
        assert(sampled==unsigned(shortIrq));
        assert(plan.direct==(shortIrq && !(ast&7)));
        if(!canBlock)assert(plan.us<=4 && !plan.sleep);
        if(!hasSignal)assert(!plan.sleep);
        if(!irq)assert(!plan.direct && (!plan.sleep || k>=32));
        if(canBlock && hasSignal && irq && !plan.direct)assert(plan.sleep && plan.us>=44);
        if(plan.direct)assert(plan.us==1 && !plan.sleep);
        ++checks;
    }
    canBlock=true;pending=0;
    for(unsigned mode=0;mode<2;mode++){
        unsigned sp=spin,sl=slept;
        uint64_t t=now;
        auto doWait=[&](unsigned k){if(mode)s.wait(k,false,1);else s.waitQueue(0,0,k,false,1);};
        s.observed=s.irqs;doWait(0);doWait(1);
        assert(now==t+42 && sp==spin && sl==slept);
        doWait(2);assert(slept==sl+44);
        pending=4;doWait(0);assert(slept==sl+88);
        canBlock=false;doWait(64);assert(slept==sl+88 && spin==sp+4);
        canBlock=true;pending=0;
    }
    unsigned tries=0,count=0;
    auto stoppedAgain=[&](){++tries;return 5ull;};
    s.latency.pause(1,stoppedAgain,[&](unsigned n){count+=n;},true);
    assert(tries==514 && count==1 && s.latency.fallbacks==1);
    s.latency.hz=24000000;
    s.latency.pause(1,stoppedAgain,[&](unsigned n){count+=n;},true);
    assert(tries==516 && count==2 && s.latency.fallbacks==2);
    printf("HES adaptive UFS %u scheduling, poll, signal and queue checks OK\n",checks);
#endif
    puts("CQ wait: no 1 ms stall on fast path, pending tail, IRQ, deadline and fallback OK");
}
'''
for flags in ([],['-DHES_CQ_WAIT=1'],['-DHES_CQ_WAIT=2'],['-DHES_CQ_WAIT=3']):
  with TemporaryDirectory() as tmp:
    subprocess.run([os.environ.get('CXX','clang++'),'-std=c++17','-Wall','-Wextra','-Werror','-fsanitize=address,undefined',
                    *flags,'-I',str(here),'-x','c++','-','-o',tmp+'/t'],input=code,text=True,check=True)
    subprocess.run([tmp+'/t'],check=True)
