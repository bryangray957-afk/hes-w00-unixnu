#include <cassert>
#include <cstddef>
#include <cstdint>
#include <cstdio>
using IOReturn=int;
enum { kIOReturnSuccess, kIOReturnBusy, kIOReturnTimeout, kIOReturnNotReady };
enum { NativeAdrenoMethodSubmit=1, NativeAdrenoMethodSubmitManifest,
       NativeAdrenoMethodSubmitManifestFlex, NativeAdrenoMethodCloseQueue };
enum { THREAD_UNINT=0, THREAD_TIMED_OUT=1, NSEC_PER_MSEC=1000000 };
enum Case { Release, Timeout, Early, Late, Closed, Replaced, Spurious, Retry,
            RetireTimeout, RetireClose, Expired, MissingTimer, MissingLock, Cases };
struct HesScanoutGuard { static constexpr uint64_t Tag=1ull<<63; void *timer; } hesScanout;
static volatile uint32_t native_adreno_scanout_waits[7];
static struct { bool retire_in_flight;int clock;int *wake_lock; } g;
static unsigned scenario,arms,tries,pauses,deadlines,retires;
static uint64_t now,generation,blocked;
static bool locked,waking,retired;
struct IOTimerEventSource {
    int setTimeoutMS(unsigned ms){assert(locked && ms==1);++arms;return 0;}
};
struct NativeAdrenoUserClient {
    uint64_t blockedScanoutSurface(){return blocked;}
    void collectFreedPages(int*){assert(false);}
    int dispatch(unsigned,const void*,size_t,void*,size_t,int*){
        assert(locked && ++tries<=4);
        if(tries==2 && scenario>=Retry && scenario<=Expired){
            g.retire_in_flight=true;blocked=0;return kIOReturnBusy;
        }
        if(tries==3 && retired)generation+=2;
        if(tries==1 || (tries==3 && retired) || (tries==2 && scenario==Replaced)){
            blocked=generation;return kIOReturnBusy;
        }
        return kIOReturnSuccess;
    }
};
struct Connection {bool live_;NativeAdrenoUserClient *core_;} conn;
static bool hesScanoutBusy(uint64_t key){assert(locked!=waking);return key==generation;}
static uint64_t mach_absolute_time(){return now;}
static void clock_interval_to_deadline(unsigned t,unsigned scale,uint64_t *end){
    assert(t==250 && scale==NSEC_PER_MSEC && ++deadlines==1 && now==0);
    *end=t*1000u;
}
static uint32_t microseconds(uint64_t a,uint64_t b){return uint32_t(b-a);}
static void unlockTimed(uint64_t*){
    assert(locked && !waking);locked=false;
    if(scenario==Early)generation=0;
}
static void lockTimed(uint64_t*){
    assert(!locked && !waking);locked=true;
    if(scenario==Late)generation=0;
    if(scenario==Closed){conn.live_=false;conn.core_=nullptr;}
}
static void IOLockLock(int *p){assert(p && !waking && !locked);waking=true;}
static void IOLockUnlock(int *p){assert(p && waking && !locked);waking=false;}
static int IOLockSleepDeadline(int *p,uint32_t *waiters,uint64_t end,int policy){
    assert(waking && !locked && p==g.wake_lock && *waiters==1 && end==250000 && !policy);
    ++pauses;
    if(scenario==Spurious && pauses<17){now++;return 0;}
    if(scenario==Timeout || scenario==Late || scenario==Closed){now=end;return THREAD_TIMED_OUT;}
    if(scenario==Replaced && pauses==1){generation++;now=240000;return 0;}
    now+=scenario>=Retry && !retired ? 220000 : 1000;
    assert(now<=end);
    generation&=HesScanoutGuard::Tag;
    return 0;
}
static void waitRetireIdleLocked(){assert(false);}
static bool waitRetireIdleLockedDeadline(uint64_t end){
    assert(locked && g.retire_in_flight && end==250000 && ++retires==1);
    if(scenario==RetireTimeout || scenario==RetireClose){
        if(scenario==RetireClose)conn.live_=false;
        now=end;return false;
    }
    now=scenario==Expired?end:245000;retired=true;g.retire_in_flight=false;return true;
}
#include "scan-wait.inc"
int main(){
    NativeAdrenoUserClient client;
    IOTimerEventSource timer;
    int lk=0;
    unsigned count=0;
    for(unsigned method=1;method<=3;method++)for(unsigned tag=0;tag<2;tag++)
    for(scenario=0;scenario<Cases;scenario++){
        conn={true,&client};g={false,0,scenario==MissingLock?nullptr:&lk};
        hesScanout.timer=scenario==MissingTimer?nullptr:&timer;
        for(auto &n:native_adreno_scanout_waits)n=0;
        generation=(tag?HesScanoutGuard::Tag:0)|1;
        now=0;blocked=0;locked=true;waking=retired=false;
        arms=tries=pauses=deadlines=retires=0;
        const int rc=submit(&conn,method);
        const bool busy=scenario==MissingLock || (scenario==MissingTimer && tag);
        const bool timed=scenario==Timeout || scenario==RetireTimeout || scenario==Expired;
        const bool closed=scenario==Closed || scenario==RetireClose;
        assert(rc==(busy?kIOReturnBusy:timed?kIOReturnTimeout:closed?kIOReturnNotReady:kIOReturnSuccess));
        assert(!native_adreno_scanout_waits[4] && locked && !waking && now<=250000);
        assert(deadlines==unsigned(!busy));
        assert(arms==(tag && !busy ? 1u+(scenario==Retry || scenario==Replaced) : 0u));
        if(scenario==Late)assert(tries==2 && !native_adreno_scanout_waits[2]);
        if(scenario==Spurious)assert(pauses==17);
        if(scenario==Closed || scenario==Timeout)assert(tries==1);
        ++count;
    }
    printf("HES scanout %u releases, races, generation changes and retire deadlines OK\n",count);
}
