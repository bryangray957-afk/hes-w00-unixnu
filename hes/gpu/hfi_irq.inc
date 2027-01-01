// HES Gen8 HWSCHED uses the firmware HFI interrupt, GIC SPI 304.
// Adapted from UniXNU-baldur BaldurA840Core.c gpu_wait_pending and its
// interrupt handler. A waiting client can consume the edge without making
// a second kernel thread runnable. Unattended completions use the worker.
// Never infer completion from an interrupt. Only Deferred::sample can
// validate the queue, EOP, retirement message and native fence together.
extern "C" IOReturn armcpu_spi_attach(uint32_t,bool,void (*)(void *),void *,uint32_t *,uint64_t *);
extern "C" IOReturn armcpu_spi_mask(uint32_t,bool);
extern "C" int armcpu_spi_claim(uint32_t,void *,bool);
extern "C" bool hesGmuMessageIrq(bool);
extern "C" int hesGmuMessageState();
extern "C" { uint64_t hes_hfi_stats[4]; unsigned hes_hfi_sequence; }

struct HesHfiIrq {
    static constexpr unsigned Line=32+304, Required=8;
    static constexpr unsigned SliceUs=2000;
    // The IRQ sees only these atomics and the boot-lifetime event. Publish
    // the fence ID and the low clock word together. Our 500 ms job timeout
    // is far shorter than a wrap of the device clock's low word.
    // Submission side holds g.lock then edgeLock. The primary ISR takes
    // only edgeLock. It must never wait for g.lock or call a scheduler
    // routine while interrupts are disabled by this critical section.
    IOSimpleLock *edgeLock;
    uint32_t armed,waitingFence,faultFence;
    uint64_t signal;
    uint64_t armedAt;
    unsigned waiters;
    bool direct;
    bool tried,attached,enabled,qualified;
    unsigned streak,missed;

    static void interrupt(void *ctx){
        auto *s=static_cast<HesHfiIrq *>(ctx);
        const uint32_t id=__atomic_load_n(&s->armed,__ATOMIC_ACQUIRE);
        const auto at=mach_absolute_time();
        const IOInterruptState state=IOSimpleLockLockDisableInterrupt(s->edgeLock);
        const auto active=__atomic_load_n(&s->armed,__ATOMIC_ACQUIRE);
        bool wake=false;
        if(!active){
            // attach can expose the level before setup masks the line.
            (void)armcpu_spi_mask(Line,true);
        }else if(id==active){
            const int source=hesGmuMessageState();
            if(source){
                // An interrupt delayed across finish/arm cannot consume a new
                // fence, mask its interrupt, or overwrite its timestamp.
                (void)armcpu_spi_mask(Line,true);
                __atomic_store_n(&s->armed,0u,__ATOMIC_RELEASE);
                // CM3 faults share the level line. Quiesce and wake the
                // validator without inventing a message or a retirement stamp.
                if(source>0)__atomic_store_n(&s->signal,(uint64_t(id)<<32)|uint32_t(at),__ATOMIC_SEQ_CST);
                else s->faultFence=id;
                wake=true;
            }
        }
        IOSimpleLockUnlockEnableInterrupt(s->edgeLock,state);
        if(wake){
            if(__atomic_load_n(&s->waitingFence,__ATOMIC_SEQ_CST)==id)
                thread_wakeup(event_t(&hesCompletion));
            else
                thread_call_enter(hesCompletion);
        }
    }
    void stop(){
        const IOInterruptState state=IOSimpleLockLockDisableInterrupt(edgeLock);
        __atomic_store_n(&armed,0u,__ATOMIC_RELEASE);
        if(attached)(void)armcpu_spi_mask(Line,true);
        IOSimpleLockUnlockEnableInterrupt(edgeLock,state);
        (void)hesGmuMessageIrq(false);
        enabled=qualified=false;
        hes_record("MARK GMU HFI POLL");
    }
    bool setup(){
        tried=true;
        unsigned opt=1;
        PE_parse_boot_argn("hes-hfi-irq",&opt,sizeof opt);
        if(opt!=1 || !hesCompletion || !armcpu_spi_claim(Line,this,true))return false;
        edgeLock=IOSimpleLockAlloc();
        if(!edgeLock){
            (void)armcpu_spi_claim(Line,this,false);
            return false;
        }
        uint32_t route=0;
        if(armcpu_spi_attach(Line,false,interrupt,this,&route,nullptr)){
            IOSimpleLockFree(edgeLock);edgeLock=nullptr;
            (void)armcpu_spi_claim(Line,this,false);
            return false;
        }
        attached=true;
        const IOInterruptState state=IOSimpleLockLockDisableInterrupt(edgeLock);
        const auto failed=armcpu_spi_mask(Line,true);
        IOSimpleLockUnlockEnableInterrupt(edgeLock,state);
        if(failed || (route&0xff07)!=0xa003 || !hesGmuMessageIrq(true)){
            stop();
            return false;
        }
        enabled=true;
        hes_record("MARK GMU HFI OBSERVE");
        return true;
    }
    bool arm(uint32_t id){
        if(!tried && !setup())return false;
        if(!enabled || !id)return false;
        direct=false;
        waiters=0;
        __atomic_store_n(&waitingFence,0u,__ATOMIC_RELEASE);
        const IOInterruptState state=IOSimpleLockLockDisableInterrupt(edgeLock);
        faultFence=0;
        armedAt=mach_absolute_time();
        __atomic_store_n(&signal,0ull,__ATOMIC_RELAXED);
        __atomic_store_n(&armed,id,__ATOMIC_RELEASE);
        const auto failed=armcpu_spi_mask(Line,false);
        IOSimpleLockUnlockEnableInterrupt(edgeLock,state);
        if(failed){stop();return false;}
        return qualified;
    }
    bool notified(uint32_t id)const{
        return enabled && id && (__atomic_load_n(&signal,__ATOMIC_SEQ_CST)>>32)==id;
    }
    void finish(uint32_t id,bool ack){
        if(!enabled)return;
        const IOInterruptState state=IOSimpleLockLockDisableInterrupt(edgeLock);
        const auto active=__atomic_load_n(&armed,__ATOMIC_ACQUIRE);
        const uint64_t seen=__atomic_load_n(&signal,__ATOMIC_ACQUIRE);
        const bool stale=active ? active!=id : faultFence ? faultFence!=id : (seen && (seen>>32)!=id);
        const bool fault=faultFence==id;
        bool failed=false;
        if(!stale && active){
            __atomic_store_n(&armed,0u,__ATOMIC_RELEASE);
            failed=armcpu_spi_mask(Line,true)!=0;
        }
        IOSimpleLockUnlockEnableInterrupt(edgeLock,state);
        if(stale)return;
        if(fault || failed || !ack){stop();return;}
        if(id && (seen>>32)==id){
            // Measure an observed HFI edge, never infer pure GPU execution
            // time from it. Exclude stale stamps and ambiguous wraparound.
            const uint64_t span=mach_absolute_time()-armedAt;
            const uint32_t before=uint32_t(seen)-uint32_t(armedAt);
            if(span<=0xffffffffu && before<=span){
                // One writer under g.lock. The display reader must never
                // wait for it or divide partial totals by the old count.
                __atomic_add_fetch(&hes_hfi_sequence,1u,__ATOMIC_ACQ_REL);
                __atomic_fetch_add(hes_hfi_stats+1,uint64_t(before),__ATOMIC_RELAXED);
                __atomic_fetch_add(hes_hfi_stats+2,span-before,__ATOMIC_RELAXED);
                if(direct)__atomic_fetch_add(hes_hfi_stats+3,1ull,__ATOMIC_RELAXED);
                __atomic_fetch_add(hes_hfi_stats,1ull,__ATOMIC_RELAXED);
                __atomic_add_fetch(&hes_hfi_sequence,1u,__ATOMIC_RELEASE);
            }
            missed=0;
            if(!qualified && ++streak>=Required){
                qualified=true;
                // Requalification is common. Retain the first and powers of
                // two, leaving every IRQ, fallback and timing sample intact.
                static unsigned wakes;
                ++wakes; // g.lock
                if(!(wakes&(wakes-1)))hes_record("MARK GMU HFI WAKE");
            }
        }else{
            // Never keep a waiter asleep when an interrupt goes missing.
            qualified=false;
            streak=0;
            if(++missed>=Required)stop();
        }
    }
    bool sleep(uint32_t id,uint64_t began,uint64_t budget){
        if(!qualified || !id || budget<=80 ||
           __atomic_load_n(&armed,__ATOMIC_ACQUIRE)!=id)return false;
        const auto elapsed=g.clock.now_us(g.clock.cookie)-began;
        if(elapsed<30 || elapsed>=budget || budget-elapsed<=40)return false;
        const uint64_t left=budget-elapsed-20;
        uint64_t dl;
        clock_interval_to_deadline(left<SliceUs?unsigned(left):SliceUs,NSEC_PER_USEC,&dl);
        // Install the event before the final IRQ check. The ISR has no
        // submission lock. An edge before registration must cancel sleep.
        if(!waiters++)__atomic_store_n(&waitingFence,id,__ATOMIC_SEQ_CST);
        const auto leave=[&](){
            if(hesArmedFence==id && !--waiters)
                __atomic_store_n(&waitingFence,0u,__ATOMIC_SEQ_CST);
        };
        if(assert_wait_deadline(event_t(&hesCompletion),THREAD_UNINT,dl)!=THREAD_WAITING){
            leave();
            return false;
        }
        if(notified(id) || __atomic_load_n(&armed,__ATOMIC_ACQUIRE)!=id){
            (void)clear_wait(current_thread(),THREAD_AWAKENED);
        }else{
            IOLockUnlock(g.lock);
            const auto reason=thread_block(THREAD_CONTINUE_NULL);
            IOLockLock(g.lock);
            if(reason==THREAD_AWAKENED && hesArmedFence==id && notified(id))direct=true;
        }
        leave();
        return true;
    }
};
static HesHfiIrq hesHfiIrq{};
