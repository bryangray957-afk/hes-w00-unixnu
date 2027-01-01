// The HFI line is a hint. A single bounded watchdog also advances a fence
// when nobody is waiting for it, or the message interrupt goes quiet.
// An old callback always samples the current job under the submission lock.
static thread_call_t hesCompletion;
#ifdef HES_GPU_PIPELINE
extern "C" void hesGmuRetirePartial() {
    // The head finished while later work is still outstanding. Queue the
    // ordinary acquire/release pass outside the lock, even without a waiter.
    if(g.published && g.fence_call)thread_call_enter(g.fence_call);
}
#endif
// Counts under the submit lock. A timeout in the polling client alone
// cannot tell whether the worker raced it or never found pending work.
extern "C" { unsigned hes_gmu_worker_stats[4]; }
extern "C" bool hesGmuCanDefer() {
    return hesCompletion && g.published && !g.retire_in_flight;
}
#ifdef HES_GMU_SINGLE_POLL
#include "HesAdmission.h"
static HesAdmission hesProducers{};
// Written/read under g.lock. Only a successful sample returning Waiting
// proves that the fence word still contains the head number minus one.
static uint32_t hesArmedFence;
static uint64_t hesLastProbeUs;
#include "hfi_irq.inc"
#endif
static void hesGmuSchedule(unsigned us) {
    uint64_t dl;
    clock_interval_to_deadline(us,NSEC_PER_USEC,&dl);
    thread_call_enter_delayed(hesCompletion,dl);
}
extern "C" void hesGmuArm(uint32_t number) {
#ifdef HES_GMU_SINGLE_POLL
    hesArmedFence=number;
    hesLastProbeUs=0;
    // Install the watchdog before unmasking. An early IRQ must not have
    // its immediate worker replaced by a later timer.
    hesGmuSchedule(hesHfiIrq.qualified?HesHfiIrq::SliceUs:125);
    hesHfiIrq.arm(number);
#else
    (void)number;
    hesGmuSchedule(125);
#endif
}
extern "C" void hesGmuWake(bool ack) {
#ifdef HES_GMU_SINGLE_POLL
    hesLastProbeUs=0;
    hesHfiIrq.finish(hesArmedFence,ack);
    hesArmedFence=0;
#else
    (void)ack;
#endif
    IOLockWakeup(g.lock,&hesCompletion,false);
}
static void hesCompletionCall(thread_call_param_t,thread_call_param_t) {
    IOLockLock(g.lock);
    unsigned outcome=0;
    if(hesGmuPending()){
#ifdef HES_GMU_SINGLE_POLL
        // One foreground poll period plus jitter. Preserve the regular
        // watchdog deadline relative to the last real HFI observation.
        const bool message=hesHfiIrq.notified(hesArmedFence);
        if(!message && hesLastProbeUs){
            const uint64_t age=g.clock.now_us(g.clock.cookie)-hesLastProbeUs;
            hesLastProbeUs=0;
            if(age<=30){
                hesGmuSchedule(125-unsigned(age));
                IOLockUnlock(g.lock);
                return;
            }
        }
#endif
        const int rc=hesGmuProgress(false);
        outcome=rc<0?3:rc>0?2:1;
        if(!rc){
#ifdef HES_GMU_SINGLE_POLL
            if(message)IOLockWakeup(g.lock,&hesCompletion,false);
            // An early message consumed the one-shot IRQ. Poll promptly
            // until the firmware publishes all remaining completion words.
            hesGmuSchedule(hesHfiIrq.qualified && !message?HesHfiIrq::SliceUs:125);
#else
            hesGmuSchedule(125);
#endif
        }
    }
    __atomic_add_fetch(hes_gmu_worker_stats+outcome,1u,__ATOMIC_RELAXED);
    IOLockUnlock(g.lock);
#ifdef HES_GMU_SINGLE_POLL
    // No foreground wait may follow an asynchronous submission. Complete
    // the native acquire/release pass now, then publish its software fence
    // via the same path as other GPUs. Never publish the raw HFI timestamp.
    if(outcome==2)fencePass(false);
#endif
}
static bool hesWaitForProducer(const bool &live,bool display
#ifdef HES_GPU_PIPELINE
        ,bool considerFollow,bool background
#endif
        ) {
#ifdef HES_GMU_SINGLE_POLL
    if(!live)return false;
    auto hasRoom=[&](){
#ifdef HES_GPU_PIPELINE
        return considerFollow && hesGmuRoom(proc_selfpid(),display);
#else
        return false;
#endif
    };
    if(!hesProducers.pick() && !g.retire_in_flight && (!hesGmuPending() || hasRoom()))return true;
    HesAdmission::Ticket me{};
#ifdef HES_GPU_PIPELINE
    hesProducers.join(me,display,background);
#else
    hesProducers.join(me,display);
#endif
    const auto start=mach_absolute_time();
    const auto began=g.clock.now_us(g.clock.cookie);
    uint64_t end;
    clock_interval_to_deadline(1000000,NSEC_PER_USEC,&end);
    bool admitted=false;
    while(live && mach_absolute_time()<end){
        const bool turn=hesProducers.pick()==&me;
        if(turn){
            if(g.retire_in_flight){
                if(!waitRetireIdleLockedDeadline(end))break;
                continue;
            }
            const int rc=hesGmuPending()?hesGmuProgress(false):1;
            if(rc){admitted=rc>0;break;}
            if(hasRoom()){admitted=true;break;}
            // Join the same qualified interrupt wait as WaitFence. Only the
            // head ticket may do this, and it must compete again on wake.
            if(hesHfiIrq.sleep(hesArmedFence,began,1000000))continue;
        }
        // Only the selected producer polls for a free descriptor slot.
        // Other clients sleep on their own ticket, including during a
        // priority change. Recheck liveness and selection after every wake.
        uint64_t dl;
        clock_interval_to_deadline(turn?250:2000,NSEC_PER_USEC,&dl);
        void *event=turn?static_cast<void *>(&hesCompletion):static_cast<void *>(&me);
        IOLockSleepDeadline(g.lock,event,dl<end?dl:end,THREAD_UNINT);
    }
    hesProducers.leave(me,admitted);
    if(auto *next=hesProducers.pick())IOLockWakeup(g.lock,next,true);
    if(!admitted)return false;
#else
    (void)display;
    if(!hesGmuPending())return true;
    const auto start=mach_absolute_time();
    int rc;
    while((rc=hesGmuProgress(false))==0){
        // The next producer needs the single shared descriptor workspace.
        // Drop g.lock while sleeping. The worker or WaitFence can retire it.
        uint64_t dl;
        clock_interval_to_deadline(250,NSEC_PER_USEC,&dl);
        IOLockSleepDeadline(g.lock,&hesCompletion,dl,THREAD_UNINT);
        if(!live)return false;
    }
    if(rc<0)return false;
#endif
    __atomic_fetch_add(hes_async_stats+2,1ull,__ATOMIC_RELAXED);
    __atomic_fetch_add(hes_async_stats+7,mach_absolute_time()-start,__ATOMIC_RELAXED);
    return true;
}
