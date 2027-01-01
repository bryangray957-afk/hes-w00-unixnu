// Run the HES-generated WaitFence loop against a deterministic completion
// worker. All times in this model are microseconds unless explicitly ns.
#include <algorithm>
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>

constexpr int kIOReturnTimeout=-1,kIOReturnNotReady=-2,kIOReturnBusy=-3;
constexpr int THREAD_UNINT=1,THREAD_TIMED_OUT=2,NSEC_PER_USEC=1000;
static uint64_t now,finish,budget,idles,checks,worker,failAt,closeAt,sleepCalls,spurious;
static uint64_t hes_async_stats[13],native_adreno_fence_wake[6],native_adreno_wait_outer[5];
static bool held,pending,failed,closed,stale,missTry;
static void *hesCompletion;
struct NativeAdrenoAbiWaitFence { uint64_t fence,timeout_ns; };
struct FenceWaiter { uint32_t fence; bool armed; FenceWaiter *next,*prev; };
static int lock,wakeLock;
static uint64_t mach_absolute_time(){return now;}
static void clock_interval_to_deadline(unsigned us,int units,uint64_t *t){
    assert(units==NSEC_PER_USEC);*t=now+us;
}
static uint64_t clockNow(void *){return now;}
static int idle(void *){assert(!held);++idles;now+=20;return 0;}
static bool hesGmuPending(){assert(held);return pending;}
static int hesGmuProgress(bool join){
    assert(held && !join);++checks;
    if(now>=failAt)failed=true;
    if(now>=finish)pending=false;
    return failed?-1:pending?0:1;
}
struct Submit {
    bool fencePending(uint32_t f){assert(held);return f==13 && pending && !stale;}
    bool hasRetiringFenceAtOrBefore(uint32_t){return false;}
};
static Submit submit;
struct Clock { void *cookie; uint64_t (*now_us)(void *); int (*idle)(void *); };
struct Global {
    Submit *submit;
    int *lock,*wake_lock;
    Clock clock;
    bool interrupts,wake_by_interrupt,published,retire_in_flight;
    FenceWaiter *waiters;
};
static Global g;
struct Core {
    int dispatch(int,const NativeAdrenoAbiWaitFence *f,size_t,void *,size_t,Clock *){
        assert(held && !f->timeout_ns && !closed);
        return (stale || failed || f->fence!=13) ? kIOReturnNotReady :
               pending ? kIOReturnTimeout : 0;
    }
};
struct Connection { Core *core_; bool live_; };
static Core core;
static Connection owner;
static void IOLockLock(int *which){assert(which==&lock && !held);held=true;}
static bool IOLockTryLock(int *which){
    if(missTry){missTry=false;return false;}
    IOLockLock(which);return true;
}
static void IOLockUnlock(int *which){assert(which==&lock && held);held=false;}
static void lockTimed(int){IOLockLock(g.lock);}
static void unlockTimed(int){IOLockUnlock(g.lock);}
static void publishSharedStatus(){assert(held);}
static bool waitRetireIdleLockedDeadline(uint64_t){assert(false);return false;}
static int IOLockSleepDeadline(int *which,void *key,uint64_t until,int how){
    assert(held && key==&hesCompletion && how==THREAD_UNINT && pending && !failed);
    assert(until>now && until+20<=budget && until-now<=(now<2000?64:125));
    ++sleepCalls;
    IOLockUnlock(which);
    // A real completion can race the sleep arm. A spurious wake can also
    // occur before the hardware has finished. Neither proves retirement.
    now=std::min({worker,until,closeAt,failAt,spurious});
    if(now==spurious)spurious=UINT64_MAX;
    if(now==worker || now==failAt || now==closeAt){
        IOLockLock(which);
        (void)hesGmuProgress(false);
        if(now==closeAt){closed=true;owner.live_=false;pending=false;}
        IOLockUnlock(which);
        worker=UINT64_MAX;
        failAt=closeAt=UINT64_MAX;
    }
    IOLockLock(which);
    return now==until ? THREAD_TIMED_OUT : 0;
}

#include "wait-loop.inc"
static void reset(uint64_t ready,uint64_t timeout=10000){
    now=idles=checks=sleepCalls=0;
    failAt=closeAt=worker=spurious=UINT64_MAX;
    finish=ready;budget=timeout;
    closed=failed=stale=held=missTry=false;pending=true;
    std::memset(hes_async_stats,0,sizeof hes_async_stats);
    g={&submit,&lock,&wakeLock,{nullptr,clockNow,idle},false,false,true,false,nullptr};
    owner={&core,true};
    hesCompletion=&submit;
}
static int run(bool ws=true,uint64_t fence=13){
    NativeAdrenoAbiWaitFence request{fence,budget*1000};
    auto s=waitLoop(&request,&owner,ws);
    assert(!held && !g.waiters && now<=budget+19);
    assert(s!=0 || (now>=finish && !failed && !pending && !closed));
    assert(hes_async_stats[10]==sleepCalls && hes_async_stats[11]<=sleepCalls);
    return s;
}
int main(){
    assert(!HesFenceWait::slice(90,89,UINT64_MAX));
    assert(HesFenceWait::slice(0,UINT64_MAX-41,UINT64_MAX)==21);
    assert(!HesFenceWait::slice(0,UINT64_MAX-40,UINT64_MAX));
    reset(0,0);assert(!run() && !sleepCalls && !idles);
    reset(1,0);assert(run()==kIOReturnTimeout && !sleepCalls && !idles);
    reset(500);assert(!run(false) && idles==25 && !sleepCalls);
    reset(400);hesCompletion=nullptr;assert(!run() && !sleepCalls);
    reset(400);g.published=false;assert(!run() && !sleepCalls);
    reset(400);g.retire_in_flight=true;assert(!run() && !sleepCalls);
    reset(400);stale=true;assert(run()==kIOReturnNotReady && !sleepCalls);
    reset(400);assert(run(true,UINT64_MAX)==kIOReturnNotReady && !sleepCalls);
    reset(400);missTry=true;assert(!run() && checks>1);
    reset(400);worker=400;assert(!run() && now==400 && hes_async_stats[11]+1==sleepCalls);
    reset(40);worker=40;assert(!run() && now==40 && !sleepCalls);
    reset(900);spurious=45;assert(!run() && now>=900 && hes_async_stats[11]+1==sleepCalls);
    reset(900);failAt=51;assert(run()==kIOReturnNotReady && now==51);
    reset(900);closeAt=51;assert(run()==kIOReturnNotReady && now==51);
    reset(900,400);assert(run()==kIOReturnTimeout && now>=400);
    uint64_t before=0,after=0,spinBefore=0,spinAfter=0,maxLate=0;
    for(unsigned us=0;us<=8333;++us){
        reset(us);assert(!run(false));before+=checks;spinBefore+=idles;
        reset(us);assert(!run());after+=checks;spinAfter+=idles;
        assert(now>=us);maxLate=std::max(maxLate,now-us);
    }
    for(unsigned t=1;t<600;++t){
        reset(800,t);assert(run()==kIOReturnTimeout && now>=t);
        if(t<=80)assert(!sleepCalls);
    }
    assert(maxLate<125 && after*3<before && spinAfter*50<spinBefore);
    std::printf("GMU WaitFence model 8334 jobs, 599 deadlines, checks %llu -> %llu, "
                "busy pauses %llu -> %llu, max observation lag %llu us\n",
                (unsigned long long)before,(unsigned long long)after,(unsigned long long)spinBefore,
                (unsigned long long)spinAfter,(unsigned long long)maxLate);
}
