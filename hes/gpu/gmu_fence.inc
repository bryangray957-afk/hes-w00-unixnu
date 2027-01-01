// WaitFence only. The first two idle pauses are the existing 20 us fast
// polls. HES has a 125 us completion worker and no routed retire IRQ.
// Both that worker and synchronous helpers sample the same HFI context.
struct HesFenceWait {
    uint64_t start,timeout;
    bool allowed;
    bool yielded=false;
    uint64_t checks=0,naps=0,expired=0,slept=0;

    static unsigned slice(uint64_t began,uint64_t now,uint64_t budget) {
        if(now<began)return 0;
        const auto elapsed=now-began;
        if(elapsed<40 || elapsed>=budget || budget-elapsed<=40)return 0;
        const auto left=budget-elapsed-20;
        const unsigned cap=elapsed<2000?64u:125u;
        return left<cap?unsigned(left):cap;
    }
    void publish() const {
        if(!checks)return;
        const uint64_t counts[]={checks,naps,expired,slept};
        for(unsigned i=0;i<4;i++)
            __atomic_fetch_add(hes_async_stats+9+i,counts[i],__ATOMIC_RELAXED);
    }
};

// Called under g.lock only after both HFI progress and the issuing ring
// report pending. Sleep releases g.lock atomically with arming the event.
// A wake, timeout or another producer always leads to a fresh fence check.
extern "C" __attribute__((noinline)) void hes_gmu_yield_locked(HesFenceWait *w,uint64_t now) {
    ++w->checks;
    if(!hesCompletion || !g.published || g.retire_in_flight || !hesGmuPending())return;
    const unsigned us=HesFenceWait::slice(w->start,now,w->timeout);
    if(!us)return;
    uint64_t deadline=0;
    clock_interval_to_deadline(us,NSEC_PER_USEC,&deadline);
    auto start=mach_absolute_time();
    int rc=IOLockSleepDeadline(g.lock,&hesCompletion,deadline,THREAD_UNINT);
    auto end=mach_absolute_time();
    if(end>=start)w->slept+=end-start;
    ++w->naps;
    if(rc==THREAD_TIMED_OUT)++w->expired;
    w->yielded=true;
}
