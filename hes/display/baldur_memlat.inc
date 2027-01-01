// SPDX-License-Identifier: BSD-2-Clause-Patent
// UniXNU-baldur 1e6e12ea, BaldurScmiMemlat.cpp runML/baldur_memlat_hint.
// One ONCE task owns CPUCP TX and all protocol state. PDP, HFI and HID
// never wait for this mailbox. No manual sysctls or background reads.
namespace hesmem {
namespace {
static Ml state{};
static thread_call_t worker;
static uint64_t untilML,retryML;
static unsigned started,failed,reported;
#ifdef HES_UI_MEMLAT
static constexpr unsigned holdML=120;
#else
static constexpr unsigned holdML=1500;
#endif

static void report(int rc,unsigned valid,unsigned bad){
    char line[96];
    snprintf(line,sizeof line,"MARK MEMLAT rc=%d p=%u st=%d seq=%u mode=%d valid=%x bad=%x rb=%d",
             rc,state.param,state.status,state.serial,state.mode,valid,bad,state.rollback);
    hes_record(line);
}

static bool initialize(){
    // HES DT limits the TX registers to 0x300 and the TX half of SRAM
    // to 0x200. Only the first 96 bytes of the latter are ever addressed.
    int rc=-100;
    MlVotes v{};
    if(tx.open(0x18830000,0x300) && ram.open(0x1d838000,0x200)){
        state.xfer=xferML;
        rc=ml_start(&state);
        if(!rc){
            rc=ml_read(&state,&v);
            if(!rc && (v.valid!=0x7ff || v.bad))rc=-9;
        }
    }
    report(rc,v.valid,v.bad);
    if(!rc)return true;
    // Never send a second command on a timed-out or faulted channel.
    if(state.running && rc!=-2 && rc!=-3 && rc!=-4)(void)ml_stop(&state);
    ram.close();tx.close();
    __atomic_store_n(&failed,1u,__ATOMIC_RELEASE);
    return false;
}

static uint64_t goalUntil(){
    if(__atomic_load_n(&failed,__ATOMIC_ACQUIRE) ||
#ifdef HES_UI_MEMLAT
       __atomic_load_n(&hes_panel_blanked,__ATOMIC_ACQUIRE) ||
#endif
       __atomic_load_n(&hes_panel_dark,__ATOMIC_ACQUIRE) ||
       __atomic_load_n(&storageFail,__ATOMIC_ACQUIRE))return 0;
    return __atomic_load_n(&untilML,__ATOMIC_ACQUIRE);
}

static void runML(thread_call_param_t,thread_call_param_t){
#ifdef HES_UI_MEMLAT
    // If a queued first hint expired, do not even open the channel.
    if(!state.running && goalUntil()<=mach_absolute_time())return;
#endif
    if(!state.running && !initialize())return;
    const uint64_t now=mach_absolute_time(),end=goalUntil();
    const int goal=end>now?1:0;
    if(state.mode!=goal && now>=retryML){
        retryML=0;
        const int rc=ml_floor(&state,goal);
        if(rc){
            // ml_floor rolls back even the slot whose reply was lost.
            // After a fault allow only a bounded-rate return to adaptive.
            if(!__atomic_exchange_n(&failed,1u,__ATOMIC_ACQ_REL))report(rc,0,0);
            if(state.mode!=0)clock_interval_to_deadline(1000,NSEC_PER_MSEC,&retryML);
        }else if(!(reported&(1u<<goal))){
            reported|=1u<<goal;
            report(0,0,0);
        }
    }
    uint64_t next=goal?end:0;
    if(retryML && (!next || retryML<next))next=retryML;
    if(next)thread_call_enter_delayed(worker,next);
    // An update can race the rearm. A shortened deadline (screen off or
    // sensor fault) must win over the old hold.
    if(goal!=(goalUntil()>mach_absolute_time()?1:0))thread_call_enter(worker);
}
}

// Called only by the existing serialized performance sampler.
static void sample(bool allowed,bool boost){
    if(__atomic_load_n(&failed,__ATOMIC_ACQUIRE))return;
    bool first=false;
    if(!started){
        if(!allowed)return;
#ifdef HES_UI_MEMLAT
        if(!boost)return;
        hes_record("MARK MEMLAT UI hold=120");
#endif
        started=1;
        worker=thread_call_allocate_with_options(runML,nullptr,
            THREAD_CALL_PRIORITY_KERNEL,THREAD_CALL_OPTIONS_ONCE);
        if(!worker){report(-101,0,0);return;}
        first=true;
    }
    if(!worker || (!first && allowed && !boost))return;
    uint64_t end=0;
    if(allowed && boost)clock_interval_to_deadline(holdML,NSEC_PER_MSEC,&end);
    const auto prev=__atomic_exchange_n(&untilML,end,__ATOMIC_ACQ_REL);
    if(first || (end ? prev<=mach_absolute_time() : prev!=0))thread_call_enter(worker);
}
} // namespace hesmem
