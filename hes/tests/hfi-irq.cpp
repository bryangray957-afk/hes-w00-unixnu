// Replay a delayed IRQ at the exact unlocked boundary using production code.
#include <cassert>
#include <cstdint>
#include <cstdio>
using IOReturn=int;
using IOInterruptState=unsigned;
using IOSimpleLock=unsigned;
using event_t=void *;
static bool claimed,masked=true,locked,allocFail,attachFail,enableFail;
static int asserted;
static unsigned simple,worker,wakes,now,hesArmedFence;
static void *hesCompletion=&worker;
static void (*beforeLock)();
static IOSimpleLock *IOSimpleLockAlloc(){return allocFail?nullptr:&simple;}
static void IOSimpleLockFree(IOSimpleLock *p){assert(p && !locked);}
static IOInterruptState IOSimpleLockLockDisableInterrupt(IOSimpleLock *p){
    assert(!locked && p);
    if(beforeLock){auto fn=beforeLock;beforeLock=nullptr;fn();}
    locked=true;return 9;
}
static void IOSimpleLockUnlockEnableInterrupt(IOSimpleLock *p,IOInterruptState state){
    assert(locked && p && state==9);locked=false;
}
static void thread_call_enter(void *p){assert(!locked && p);++worker;}
static void thread_wakeup(event_t){assert(!locked);++wakes;}
static void hes_record(const char *){assert(!locked);}
static uint64_t mach_absolute_time(){return ++now;}
static void PE_parse_boot_argn(const char *,unsigned *,unsigned){}
static void clock_interval_to_deadline(unsigned,int,uint64_t *dl){*dl=5;}
static int assert_wait_deadline(void *,int,uint64_t){return 0;}
static void *current_thread(){return nullptr;}
static int clear_wait(void *,int){return 0;}
static int thread_block(int){return 0;}
static void IOLockLock(int){}
static void IOLockUnlock(int){}
enum {NSEC_PER_USEC=1000,THREAD_UNINT=1,THREAD_WAITING=2,THREAD_AWAKENED=3,THREAD_CONTINUE_NULL=0};
static struct {int lock;struct {int cookie;uint64_t now_us(int){return now;}} clock;}g;
#include "../gpu/hfi_irq.inc"
extern "C" int armcpu_spi_claim(uint32_t,void *,bool on){assert(!locked);claimed=on;return 1;}
extern "C" int armcpu_spi_attach(uint32_t,bool,void (*)(void *),void *,uint32_t *r,uint64_t *){
    assert(claimed && !locked);*r=0xa003;return attachFail;
}
extern "C" int armcpu_spi_mask(uint32_t line,bool mask){
    assert(line==336 && locked);masked=mask;return enableFail && !mask;
}
extern "C" bool hesGmuMessageIrq(bool){assert(!locked);return true;}
extern "C" int hesGmuMessageState(){assert(locked);return asserted;}
int main(){
    HesHfiIrq a{},b{};
    allocFail=true;assert(!a.setup() && !claimed && !a.edgeLock);
    allocFail=false;attachFail=true;assert(!b.setup() && !claimed && !b.edgeLock);
    attachFail=false;
    auto &h=hesHfiIrq;
    assert(!h.arm(0) && h.enabled && masked);
    h.arm(100);assert(h.armed==100 && !masked);
    asserted=true;
    beforeLock=[](){hesHfiIrq.finish(100,true);hesHfiIrq.arm(115);};
    h.interrupt(&h);
    assert(!locked && h.armed==115 && !masked && !worker && !wakes && !h.signal);
    h.finish(100,false);assert(h.armed==115 && !masked && h.enabled);
    asserted=false;h.interrupt(&h);assert(!masked && h.armed==115);
    asserted=true;h.interrupt(&h);assert(masked && h.notified(115) && worker==1);
    h.interrupt(&h);assert(worker==1 && masked);
    h.finish(115,true);h.arm(121);h.waitingFence=121;
    h.interrupt(&h);assert(h.notified(121) && masked && wakes==1 && worker==1);
    h.finish(121,true);
    // An IRQ already at entry with no armed ID must not mask the next arm.
    beforeLock=[](){hesHfiIrq.arm(135);};
    h.interrupt(&h);assert(h.armed==135 && !masked && !h.signal);
    h.finish(135,true);
    asserted=-1;h.arm(136);h.interrupt(&h);
    assert(masked && !h.armed && !h.notified(136) && worker==2 && !locked);
    h.interrupt(&h);assert(worker==2 && masked);
    h.finish(135,false);assert(h.enabled);
    h.finish(136,true);assert(!h.enabled && masked);
    h.enabled=true;
    enableFail=true;assert(!h.arm(137) && masked && !h.enabled && !locked);
    puts("GMU HFI stale IRQ, fresh edge, direct wake and polling fallback OK");
}
