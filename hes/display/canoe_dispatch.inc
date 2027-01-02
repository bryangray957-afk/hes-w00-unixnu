// Queue unrelated reads without holding diskLock. The two lane workers own
// the rings. A consumer keeps its slot through verification and delivery.
extern "C++" {
struct CanoeDispatch {
    hesufs::CanoePool pool{};
    IOLock *gate=nullptr;
    thread_call_t worker=nullptr;
    bool running=false;
#ifdef HES_UFS_DATA
    unsigned dataWaiters=0;
    void dataError(unsigned id,unsigned status){
        IOLockLock(gate);
        pool.dataStatus[id]=status;
        IOLockUnlock(gate);
    }
#endif
    bool sleeping[hesufs::CanoePool::slots]{};
    unsigned queueReport[3]{};
    unsigned issued=0,paired=0,exhausted=0,stats=0;
#ifdef HES_BALDUR_DESKTOP
    // BaldurUfs RootCommands.h hostRetryable. The CQ has positively
    // acknowledged a refused READ(10). Retain the original Active job
    // (including both staging slots or IOVAs) until both lanes drain.
    uint8_t attempts[hesufs::CanoePool::slots]{};
    uint64_t refusedMask=0;
    unsigned retryUs=0;
    bool refused(unsigned id){
        IOLockLock(gate);
        bool ok=id<pool.slots && pool.job[id].state==pool.Active &&
                !(refusedMask&(1ull<<id)) && attempts[id]<50;
#ifdef HES_UFS_DATA
        if(!ok && id<pool.slots && pool.job[id].data && pool.job[id].state==pool.Active &&
           attempts[id]==50 && !(refusedMask&(1ull<<id))){
            pool.dataStatus[id]=0x28;
            IOLockUnlock(gate);
            ready(id);
            return true;
        }
#endif
        if(ok){
            refusedMask|=1ull<<id;
            const unsigned n=attempts[id]++;
            const unsigned pause=n<4?50u<<n:1000u;
            if(pause>retryUs)retryUs=pause;
        }
        IOLockUnlock(gate);
        return ok;
    }
    // Called with gate held after the MMIO lease and diskLock are released.
    // One backoff per batch. A newly queued read retains its place.
    bool retryRefused(){
        IOLockUnlock(gate);
        IODelay(retryUs);
        IOLockLock(gate);
        retryUs=0;
        if(pool.failed || __atomic_load_n(&storageFail,__ATOMIC_ACQUIRE))return false;
        for(unsigned i=0;i<pool.slots;++i){
            if(!(refusedMask&(1ull<<i)))continue;
            if(pool.job[i].state!=pool.Active || pool.n>=pool.slots)return false;
            pool.job[i].state=pool.Queued;
            pool.fifo[(pool.head+pool.n++)%pool.slots]=i;
        }
        refusedMask=0;
        return true;
    }
#endif
#ifdef HES_UFS_WIDE
#include "canoe_parallel.inc"
#endif
    static void run(thread_call_param_t ctx,thread_call_param_t){
        static_cast<CanoeDispatch *>(ctx)->drain();
    }
    void start(){
        if(readLimit!=14 || !(gate=IOLockAlloc()))return;
        auto candidate=thread_call_allocate_with_priority(run,this,THREAD_CALL_PRIORITY_KERNEL_HIGH);
        if(!candidate)return;
        IOLockLock(diskLock);
        canoeIO.start();
        if(!canoeIO.engine.active || canoeIO.engine.failed)candidate=nullptr;
#ifdef HES_UFS_WIDE
        // The CPU never writes payload extents after handoff. Clean the
        // inherited contents once, before any reader can acquire a slot.
        if(candidate)for(unsigned i=0;i<4;i++)
            canoeIO.syncData(pool.offset(i),pool.width*4096);
#ifdef HES_ROOT_STAGE
        if(candidate && hesRootMemory.ready){
            // The allocation was zeroed by the CPU before S1 activation.
            // Clean exactly once, before publication to the first client.
            using R=hesufs::RootRead;
            if(!diskIO.stride || !hesUfsDomain.attached() || canoeIO.engine.rings<=2 ||
               canoeIO.engine.macDepth<pool.staged)
                hesRootMemory.ready=false;
            else{
                for(auto p:hesRootMemory.va)for(unsigned i=0;i<R::stride;i+=diskIO.stride)
                    __asm__ volatile("dc civac, %0"::"r"(p+i):"memory");
                __asm__ volatile("dsb sy" ::: "memory");
            }
        }
#endif
        if(candidate && canoeIO.signal && canoeIO.engine.macDepth>1){
            // XNU kernel-high is serial. The peer needs a separate,
            // parallel group so the coordinator need not sleep to run it.
            peer=thread_call_allocate_with_priority(other,this,THREAD_CALL_PRIORITY_KERNEL);
            if(peer)canoeIO.prepareEsi();
        }
        if(candidate && peer && canoeIO.engine.rings>2 && canoeIO.engine.macDepth>pool.staged)
            pool.clientSlots=canoeIO.engine.macDepth;
#endif
        __atomic_store_n(&worker,candidate,__ATOMIC_RELEASE);
        IOLockUnlock(diskLock);
    }
    // Under gate. Merge only already queued neighbours, retaining each
    // borrower's DMA extent until its own release.
    unsigned take(){
        unsigned id=pool.take();
        if(!pool.n || id==pool.slots)return id;
        auto &a=pool.job[id];
#ifdef HES_BALDUR_DESKTOP
        // Keep the exact CDB of a retry. Neither half can be absorbed
        // into a new request, even when it happens to be adjacent.
        if(attempts[id] || attempts[pool.fifo[pool.head]])return id;
#endif
        const auto &b=pool.job[pool.fifo[pool.head]];
        if(!a.client && !b.client && a.lba+a.pages==b.lba && pool.sameGroup(a.lba,a.pages+b.pages) &&
           hesufs::CanoeMcq::allowed(a.lba,a.pages+b.pages,true,true)){
            a.second=pool.take();
            a.extra=b.pages;
        }
        return id;
    }
    unsigned pop(hesufs::CanoePool::Job &job){
        IOLockLock(gate);
        unsigned id=take();
        if(id<pool.slots)job=pool.job[id];
        IOLockUnlock(gate);
        return id;
    }
    void ready(unsigned id){
        IOLockLock(gate);
#ifdef HES_BALDUR_DESKTOP
        attempts[id]=0;
#endif
        unsigned second=pool.job[id].second;
#ifdef HES_UFS_DATA
        if(!pool.job[id].data)
#endif
        {
        if(pool.job[id].lba>=heslba::app1)__atomic_add_fetch(&hesTableReads,1u+unsigned(second<pool.slots),__ATOMIC_RELAXED);
        __atomic_add_fetch(&storageReads,pool.job[id].pages+pool.job[id].extra,__ATOMIC_RELAXED);
        __atomic_store_n(&storageLast,pool.job[id].lba,__ATOMIC_RELAXED);
        }
        pool.finish(id,second,true);
        if(sleeping[id])IOLockWakeup(gate,&pool.job[id],true);
        if(second<pool.slots && sleeping[second])IOLockWakeup(gate,&pool.job[second],true);
        IOLockUnlock(gate);
    }
    void drain(){
        IOLockLock(gate);
        for(;;){
            if(!pool.n){running=false;IOLockUnlock(gate);return;}
            IOLockUnlock(gate);
            uint64_t queued=hesDeviceClock();
            IOLockLock(diskLock);
            uint64_t start=hesDeviceClock();
            __atomic_add_fetch(&hesLockTicks,start-queued,__ATOMIC_RELAXED);
            diskIO.routeTicks=0;diskIO.rootRead=true;
            diskIO.shorts=diskIO.sleeps=0;
            unsigned before=canoeIO.engine.pairs;
            bool ok=!__atomic_load_n(&storageFail,__ATOMIC_RELAXED);
#ifdef HES_UFS_WIDE
            bool split=peer!=nullptr;
            if(ok && split)ok=canoeIO.transact([&](){return concurrent();});
            else
#endif
            if(ok)ok=canoeIO.stream(*this);
            diskIO.rootRead=false;
            uint64_t elapsed=hesDeviceClock()-start;
            __atomic_add_fetch(&hesBusyTicks,elapsed,__ATOMIC_RELAXED);
            __atomic_add_fetch(&hesRouteTicks,diskIO.routeTicks,__ATOMIC_RELAXED);
            __atomic_add_fetch(&hesShortPolls,diskIO.shorts,__ATOMIC_RELAXED);
            __atomic_add_fetch(&hesSleepPolls,diskIO.sleeps,__ATOMIC_RELAXED);
            __atomic_add_fetch(&hesReadOps,1u,__ATOMIC_RELAXED);
            if(elapsed>__atomic_load_n(&hesWorstTicks,__ATOMIC_RELAXED))
                __atomic_store_n(&hesWorstTicks,elapsed>0xffffffffull?~0u:unsigned(elapsed),__ATOMIC_RELAXED);
            if(ok){
                __atomic_add_fetch(&issued,1u,__ATOMIC_RELAXED);
                __atomic_add_fetch(&paired,canoeIO.engine.pairs-before,__ATOMIC_RELAXED);
            }else if(!__atomic_load_n(&storageFail,__ATOMIC_RELAXED))
                __atomic_store_n(&storageFail,0x60u+canoeIO.engine.failed,__ATOMIC_RELAXED);
            unsigned peakDepth=canoeIO.engine.peak;
            __atomic_store_n(&stats,((peakDepth&15)<<8)|((peakDepth&16)<<3)|(peakDepth&96)|
                             (canoeIO.engine.refills<<12),__ATOMIC_RELAXED);
#ifdef HES_UFS_WIDE
            __atomic_store_n(queueReport,canoeIO.engine.maximumQueues,__ATOMIC_RELAXED);
            __atomic_store_n(queueReport+1,canoeIO.engine.completedMask,__ATOMIC_RELAXED);
            __atomic_store_n(queueReport+2,canoeIO.engine.pollCompleted,__ATOMIC_RELAXED);
            unsigned pairs=canoeIO.engine.rings/2-1;
            __atomic_store_n(&hesIts.report,((pairs&3)<<29)|((pairs>>2)<<23)|
                (unsigned(canoeIO.engine.pollCompleted!=0)<<31)|(hesIts.its.detail<<26)|(hesIts.its.stage<<20)|(unsigned(canoeIO.esiReady)<<24),__ATOMIC_RELEASE);
#endif
            canoeIO.publish();
            IOLockUnlock(diskLock);
#ifdef HES_PDP_READ_ACTIVITY
            HES_PDP_READ_ACTIVITY();
#endif
            IOLockLock(gate);
#ifdef HES_BALDUR_DESKTOP
            if(ok && refusedMask && !retryRefused()){
                if(!__atomic_load_n(&storageFail,__ATOMIC_ACQUIRE))
                    __atomic_store_n(&storageFail,0x60u+13u,__ATOMIC_RELEASE);
                ok=false;
            }
#endif
            if(!ok){
                pool.finish(0,pool.slots,false);
#ifdef HES_UFS_DATA
                if(dataWaiters)IOLockWakeup(gate,&pool,false);
#endif
                for(auto &job:pool.job)IOLockWakeup(gate,&job,false);
            }
        }
    }
};
static CanoeDispatch dispatchIO;
}
#ifdef HES_READ_METER
#if defined(HES_ROOT_STAGE) && defined(HES_S1_DIAG) && defined(HES_STAGE_STREAM)
static void hesRootSnapshot(unsigned,unsigned);
#endif
// Only on a registry query. No per-command work and no disk or queue locks.
// These are the same global counters as EP0, including prefetch and tables.
extern "C" void hesReadMeter(char *line){
    uint64_t hz;
    __asm__ volatile("mrs %0, cntfrq_el0":"=r"(hz));
    uint64_t ticks=hesDeviceClock();
    unsigned pages=__atomic_load_n(&storageReads,__ATOMIC_RELAXED);
    unsigned demand=__atomic_load_n(&hesDemandPages,__ATOMIC_RELAXED);
    unsigned error=unsigned(!hz || hz>0xffffffffull ||
        __atomic_load_n(&storageFail,__ATOMIC_RELAXED) || hesIntegrity());
    snprintf(line,96,"MARK UFSMETER t=%llu hz=%u p=%u d=%u err=%u",
             (unsigned long long)ticks,unsigned(hz),pages,demand,error);
    // IORegistry clients can enumerate repeatedly. Bound optional USB
    // telemetry independently of the value delivered to the caller.
    static uint64_t last;
    uint64_t prior=__atomic_load_n(&last,__ATOMIC_RELAXED);
#ifdef HES_STAGE_STREAM
    // The guest takes 13 snapshots (one probe and six pairs). Permit a
    // burst of 16 after idle, still replenishing at four per second.
    // Number all queries so the host can reject USB gaps. A racing
    // serializer may lose a trace slot but must never spin for it.
    static unsigned queries;
    const auto query=__atomic_add_fetch(&queries,1u,__ATOMIC_RELAXED);
    if(error || !ticks || hz<4 || !__atomic_load_n(&hes_dock_snapshot[0],__ATOMIC_ACQUIRE))return;
    const uint64_t step=(hz+3)/4;
    const uint64_t start=ticks>prior?ticks:prior;
    if(start-ticks>15*step || start>~uint64_t(0)-step ||
       !__atomic_compare_exchange_n(&last,&prior,start+step,false,__ATOMIC_RELAXED,__ATOMIC_RELAXED))return;
    char note[96];
    snprintf(note,sizeof(note),"MARK METER2 q=%u t=%llu h=%u p=%u d=%u",
             query,(unsigned long long)ticks,unsigned(hz),pages,demand);
    hes_record(note);
#if defined(HES_ROOT_STAGE) && defined(HES_S1_DIAG)
    hesRootSnapshot(query,unsigned(hz));
#endif
#else
    if(!error && ticks>prior && ticks-prior>=hz/4 &&
       __atomic_load_n(&hes_dock_snapshot[0],__ATOMIC_ACQUIRE) &&
       __atomic_compare_exchange_n(&last,&prior,ticks,false,__ATOMIC_RELAXED,__ATOMIC_RELAXED))
        hes_record(line);
#endif
}
#endif
extern "C" unsigned hesWideLimit(){return __atomic_load_n(&dispatchIO.worker,__ATOMIC_ACQUIRE)?hesufs::CanoePool::width:0;}
extern "C" unsigned hesAheadCeiling(){
#if defined(HES_UFS_IDLE_OPP) && defined(HES_STORE_PROBE)
#if defined(HES_STAGE_TOUCH) && defined(HES_BALDUR_DESKTOP) && defined(HES_UI_POWER) && defined(HES_BALANCED_DVFS) && !defined(HES_BALDUR_DVFS)
    // This hint only limits speculative pages. A touch clears quiet before
    // the CPU worker runs. Do not take a lock or raise a vote on this path.
    if(hesPerf.quiet() && __atomic_load_n(&hes_dock_snapshot[0],__ATOMIC_ACQUIRE)){
        const auto touch=__atomic_load_n(&hesPerf.lastInput.until,__ATOMIC_ACQUIRE);
        const auto now=mach_absolute_time();
        if(!touch || (touch<=now && HesPerfWorker::millis(now-touch)>=4000))
            return hesufs::CanoePool::width;
    }
#endif
    if(__atomic_load_n(&hes_dock_snapshot[0],__ATOMIC_RELAXED))return 128;
#endif
    return 512;
}
static unsigned hesQueueRead(unsigned lba,unsigned pages,bool speculative,unsigned *next=nullptr,
        uint64_t client=0,const hesufs::CanoePool::Scatter *sg=nullptr,uint64_t nextClient=0,bool medium=false){
    auto &s=dispatchIO;
    if(next)*next=s.pool.slots;
    // Client pairs carry their total page count. Staged neighbours always
    // retain separate lengths and their own completion tags.
    if(!hesWideLimit() || !hesufs::CanoeMcq::allowed(lba,pages,true,nextClient!=0))return s.pool.slots;
    if(nextClient && (next || !client || sg || medium || pages<=s.pool.width ||
                      !s.pool.sameGroup(lba,pages)))
        return s.pool.slots;
    IOLockLock(s.gate);
    if(speculative){
        unsigned available=0;
        for(unsigned i=0;i<4;i++)available+=s.pool.available(i,s.pool.width);
        // Leave two whole staging extents for peers, also on a paired loan.
        if(s.pool.n || available<(next?4u:3u)){IOLockUnlock(s.gate);return s.pool.slots;}
    }
#ifdef HES_STAGE_MEDIUM
    unsigned slot=medium?s.pool.stageMedium(lba,pages):s.pool.submit(lba,pages,client,sg,nextClient);
    if(medium && slot==s.pool.slots){IOLockUnlock(s.gate);return slot;}
#else
    (void)medium;
    unsigned slot=s.pool.submit(lba,pages,client,sg,nextClient);
#endif
    if(slot==s.pool.slots){
        __atomic_add_fetch(&s.exhausted,1u,__ATOMIC_RELAXED);
        IOLockUnlock(s.gate);return s.pool.slots;
    }
    // Distinct staged buffers may be consumed independently. Direct pairs
    // use the two PRDs in a single tag and never borrow a staging slot.
    if(next && !client && !sg && hesufs::CanoeMcq::allowed(lba,pages*2,true,true) &&
       s.pool.sameGroup(lba,pages*2))*next=s.pool.submit(lba+pages,pages);
    if(!s.running){s.running=true;thread_call_enter(s.worker);}
#ifdef HES_UFS_WIDE
    else if(s.acceptPeer)s.launchPeer();
    else if(s.waiting)IOLockWakeup(s.gate,&s.joined,true);
#endif
    IOLockUnlock(s.gate);
    return slot;
}
#ifdef HES_STAGE_MEDIUM
extern "C" unsigned hesWideMedium(unsigned lba,unsigned pages){
#ifdef HES_STAGE_TOUCH
    // The input worker publishes this timestamp in the same clock domain.
    // A touch only affects admission. Expiry never revokes a queued loan.
    const bool large=pages>hesufs::CanoePool::width/2;
    if(large){
        if(pages>hesufs::CanoePool::width ||
           !__atomic_load_n(&hes_dock_snapshot[0],__ATOMIC_ACQUIRE))return hesufs::CanoePool::slots;
        auto input=__atomic_load_n(&hesPerf.lastInput.until,__ATOMIC_ACQUIRE);
        auto now=mach_absolute_time();
        if(!input || input>now || HesPerfWorker::millis(now-input)>=6000)
            return hesufs::CanoePool::slots;
    }
#else
    constexpr bool large=false;
#endif
#ifdef HES_LOGIN_DIRECT
    // Only change the admission of new loans. Already queued jobs keep
    // their original completion and verification paths across both edges.
    static unsigned phase=0,skipped=0;
    if(__atomic_load_n(&phase,__ATOMIC_ACQUIRE)!=2 &&
       __atomic_load_n(&hes_first_event[3],__ATOMIC_ACQUIRE)){
        static uint64_t deadline=0;
        auto end=__atomic_load_n(&deadline,__ATOMIC_ACQUIRE);
        if(!end){
            uint64_t limit=0,empty=0;
            clock_interval_to_deadline(35000,1000000,&limit);
            end=__atomic_compare_exchange_n(&deadline,&empty,limit,false,
                __ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE)?limit:empty;
        }
        bool dock=__atomic_load_n(&hes_dock_snapshot[0],__ATOMIC_ACQUIRE)!=0;
        bool resume=dock || mach_absolute_time()>=end;
        unsigned old=0;
        bool report=resume?__atomic_exchange_n(&phase,2u,__ATOMIC_ACQ_REL)!=2:
            __atomic_compare_exchange_n(&phase,&old,1u,false,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE);
        if(report){
            char line[88];
            snprintf(line,sizeof(line),"MARK LOGINIO ms=%u mode=%u bypass=%u",hesBootMs(),
                dock?2u:resume?3u:1u,__atomic_load_n(&skipped,__ATOMIC_RELAXED));
            hes_record(line);
        }
        if(!resume && __atomic_load_n(&phase,__ATOMIC_ACQUIRE)==1){
            __atomic_add_fetch(&skipped,1u,__ATOMIC_RELAXED);
            return hesufs::CanoePool::slots;
        }
    }
#endif
    unsigned id=hesQueueRead(lba,pages,false,nullptr,0,nullptr,0,true);
    // Separate cohorts so older MARK STAGE captures remain comparable.
    struct Counts {unsigned tries,accepted,blocks;};
    static Counts totals[2]{};
    auto &stats=totals[large];
    if(id<hesufs::CanoePool::staged){
        __atomic_add_fetch(&stats.accepted,1u,__ATOMIC_RELAXED);
        __atomic_add_fetch(&stats.blocks,pages,__ATOMIC_RELAXED);
    }
    unsigned n=__atomic_add_fetch(&stats.tries,1u,__ATOMIC_RELAXED);
    if(!(n&(n-1)) || !(n&(large?1023u:16383u))){
        char line[88];
        snprintf(line,sizeof(line),large?"MARK STAGEUI tries=%u accepted=%u pages=%u":
            "MARK STAGE tries=%u accepted=%u pages=%u",n,
            __atomic_load_n(&stats.accepted,__ATOMIC_RELAXED),__atomic_load_n(&stats.blocks,__ATOMIC_RELAXED));
        hes_record(line);
    }
    return id;
}
#endif
#ifdef HES_STAGE_STREAM
extern "C" unsigned hesWideStreamPair(unsigned lba,unsigned pages,unsigned *next){
    using Pool=hesufs::CanoePool;
    if(!next)return Pool::slots;
    *next=Pool::slots;
    if(pages!=Pool::width || !Pool::sameGroup(lba,2*pages) ||
       !hesufs::CanoeMcq::allowed(lba,2*pages,true,true) ||
       !__atomic_load_n(&hes_dock_snapshot[0],__ATOMIC_ACQUIRE))return Pool::slots;
    // Admission and reservation share the dispatch gate. These are two
    // demanded slices, never a read beyond the caller's requested range.
    const auto id=hesQueueRead(lba,pages,true,next);
    static unsigned tries,paired;
    if(id<Pool::staged && *next<Pool::staged)__atomic_add_fetch(&paired,1u,__ATOMIC_RELAXED);
    const auto n=__atomic_add_fetch(&tries,1u,__ATOMIC_RELAXED);
    if(!(n&(n-1)) || !(n&1023u)){
        const auto accepted=__atomic_load_n(&paired,__ATOMIC_RELAXED);
        char line[88];
        snprintf(line,sizeof(line),"MARK STAGEPAIR tries=%u accepted=%u pages=%u",
                 n,accepted,accepted*2*Pool::width);
        hes_record(line);
    }
    return id;
}
#endif
extern "C" unsigned hesWideSubmit(unsigned lba,unsigned pages){return hesQueueRead(lba,pages,false);}
extern "C" unsigned hesWidePair(unsigned lba,unsigned pages,unsigned *next){
    return hesQueueRead(lba,pages,false,next);
}
extern "C" unsigned hesWideSpare(unsigned lba,unsigned pages){return hesQueueRead(lba,pages,true);}
static bool hesWaitSlot(unsigned slot,bool direct){
    auto &s=dispatchIO;
    if(slot>=s.pool.slots || !hesWideLimit())return false;
    IOLockLock(s.gate);
    auto &job=s.pool.job[slot];
    while(job.state==s.pool.Queued || job.state==s.pool.Active){
        s.sleeping[slot]=true;
        IOLockSleep(s.gate,&job,THREAD_UNINT);
        s.sleeping[slot]=false;
    }
    bool ok=job.state==s.pool.Ready && bool(job.client)==direct;
    IOLockUnlock(s.gate);
    return ok;
}
#ifdef HES_ROOT_STAGE
#include "canoe_root.inc"
#endif
extern "C" const unsigned char *hesWideWait(unsigned slot){
    if(!hesWaitSlot(slot,false))return nullptr;
    return reinterpret_cast<const unsigned char *>(diskIO.buf+dispatchIO.pool.offset(slot));
}
extern "C" const unsigned char *hesWideRead(unsigned lba,unsigned pages,unsigned *id){
    if(!id)return nullptr;
    unsigned slot=hesWideSubmit(lba,pages);
    const unsigned char *data=hesWideWait(slot);
    if(data)*id=slot;
    return data;
}
extern "C" void hesWideRelease(unsigned id){
    auto &s=dispatchIO;
    IOLockLock(s.gate);
    s.pool.release(id);
#ifdef HES_UFS_DATA
    if(s.dataWaiters)IOLockWakeup(s.gate,&s.pool,false);
#endif
    IOLockUnlock(s.gate);
}
