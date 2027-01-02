// Included in the staged HES ArmCpu after its PSCI and GIC helpers.
// One power worker prepares the policy. No locks, allocations, timed
// callbacks, or printing on the idle/interrupt path.
extern "C" boolean_t PE_parse_boot_argn(const char *arg_string, void *arg_ptr, int max_arg);
namespace hesc4 {
struct alignas(128) Counts {
    uint64_t calls,returns,deepCalls,deepReturns;
};
static Counts counts[8];
static unsigned enabled,delivered,darkMode,deepAllowed=1u;
static int error;
static uint64_t threshold[2],deepThreshold;
static void received(unsigned cpu){
    if(cpu<8 && !(__atomic_load_n(&delivered,__ATOMIC_RELAXED)&(1u<<cpu)))
        __atomic_fetch_or(&delivered,1u<<cpu,__ATOMIC_RELEASE);
}
static int prepare(){
    if(!__atomic_load_n(&gBootRegistered,__ATOMIC_ACQUIRE) || !armcpu_gic_ready ||
       gSpiIpi || gBootLogicalId || gSpiCpuArg!=0 || gPsciIdleInstalled ||
       gSleepEnabled || !gCounterHz || gCounterHz>1000000000ull)return -101;
    bool hvc=false;
    if(!psciConduit(&hvc) || hvc)return -102;
    int version=int32_t(psciCall(false,0x84000000u,0,0,0));
    if(version<0x10000)return -103;
    int feature=int32_t(psciCall(false,0x8400000au,suspend,0,0));
    if(feature<0)return -104;
    threshold[0]=minimum(gCounterHz,1);
    threshold[1]=minimum(gCounterHz,7);
    deepThreshold=deepMinimum(gCounterHz);
    unsigned ds=1u;
    if(PE_parse_boot_argn("hes-deepsleep",&ds,sizeof ds) && ds==0u)
        __atomic_store_n(&deepAllowed,0u,__ATOMIC_RELEASE);
    return 0;
}
}
extern "C" void hes_c4_set_dark(bool dark){
    __atomic_store_n(&hesc4::darkMode,dark?1u:0u,__ATOMIC_RELEASE);
}
extern "C" void hes_c4_deep_stats(unsigned *calls,unsigned *returns,unsigned *allowed){
    unsigned c=0,r=0;
    for(unsigned i=1;i<8;i++){
        c+=unsigned(__atomic_load_n(&hesc4::counts[i].deepCalls,__ATOMIC_RELAXED));
        r+=unsigned(__atomic_load_n(&hesc4::counts[i].deepReturns,__ATOMIC_RELAXED));
    }
    if(calls)*calls=c;
    if(returns)*returns=r;
    if(allowed)*allowed=__atomic_load_n(&hesc4::deepAllowed,__ATOMIC_ACQUIRE);
}
extern "C" void hes_c4_cancel(){
    __atomic_store_n(&hesc4::enabled,0u,__ATOMIC_RELEASE);
}
extern "C" int hes_c4_idle(unsigned cpu){
    using namespace hesc4;
    if(!__atomic_load_n(&enabled,__ATOMIC_ACQUIRE) ||
       !routable(cpu,__atomic_load_n(&gCoreOnlineMask,__ATOMIC_ACQUIRE),
                 __atomic_load_n(&delivered,__ATOMIC_ACQUIRE)) ||
       ml_is_quiescing() || debuggerRendezvous())return 0;
    uint64_t ctl,at,daif,group,pmr,pending;
    __asm__ volatile("isb\n\tmrs %0, cntv_ctl_el0\n\tmrs %1, cntv_cval_el0\n\t"
                     "mrs %2, daif\n\tmrs %3, icc_igrpen1_el1\n\t"
                     "mrs %4, icc_pmr_el1\n\tmrs %5, icc_hppir1_el1"
                     : "=r"(ctl),"=r"(at),"=r"(daif),"=r"(group),"=r"(pmr),"=r"(pending)
                     : : "memory");
    const uint64_t now=counter();
    const uint64_t c4Min=threshold[cpu>=6];
    if(!eligible(ctl,daif,group,pmr,pending,at,now,c4Min) ||
       !__atomic_load_n(&enabled,__ATOMIC_ACQUIRE) ||
       __atomic_load_n(&error,__ATOMIC_ACQUIRE))return 0;
    const unsigned target=selectState(__atomic_load_n(&darkMode,__ATOMIC_ACQUIRE)!=0,
                                      __atomic_load_n(&deepAllowed,__ATOMIC_ACQUIRE)!=0,
                                      at-now,c4Min,deepThreshold);
    const unsigned useState=target?target:state;
    auto &row=counts[cpu];
    if(useState==cl5State)__atomic_fetch_add(&row.deepCalls,1ull,__ATOMIC_RELAXED);
    else __atomic_fetch_add(&row.calls,1ull,__ATOMIC_RELAXED);
    __asm__ volatile("dsb sy" ::: "memory");
    const int rc=int32_t(psciCall(false,hesc4::suspend,useState,0,0));
    __asm__ volatile("isb" ::: "memory");
    if(useState==cl5State){
        if(rc)__atomic_store_n(&deepAllowed,0u,__ATOMIC_RELEASE);
        else __atomic_fetch_add(&row.deepReturns,1ull,__ATOMIC_RELAXED);
    }else if(rc){
        __atomic_store_n(&error,rc,__ATOMIC_RELEASE);
        hes_c4_cancel();
    }else __atomic_fetch_add(&row.returns,1ull,__ATOMIC_RELAXED);
    return 1; // Even a rejected request ends this idle attempt.
}
extern "C" bool hes_c4_sample(bool rest,unsigned ms,unsigned *out){
    using namespace hesc4;
    static bool checked;
    static unsigned last,reported;
    static int previous;
    if(!rest)hes_c4_cancel();
    if(rest && !checked){
        int rc=prepare();
        checked=true;
        if(rc)__atomic_store_n(&error,rc,__ATOMIC_RELEASE);
    }
    if(!checked)return false;
    const int rc=__atomic_load_n(&error,__ATOMIC_ACQUIRE);
    unsigned ready=__atomic_load_n(&delivered,__ATOMIC_ACQUIRE);
    if(rest && !rc && (ready&mask)==mask &&
       __atomic_load_n(&gCoreOnlineMask,__ATOMIC_ACQUIRE)==255u)
        __atomic_store_n(&enabled,1u,__ATOMIC_RELEASE);
    if(last && rc==previous && ms-last<(reported?60000u:3000u))return false;
    unsigned active=0,calls=0,returns=0;
    for(unsigned i=1;i<8;i++){
        auto done=__atomic_load_n(&counts[i].returns,__ATOMIC_RELAXED);
        if(done)active|=1u<<i;
        calls+=unsigned(__atomic_load_n(&counts[i].calls,__ATOMIC_RELAXED));
        returns+=unsigned(done);
    }
    last=ms;previous=rc;reported=active==mask || rc;
    out[0]=ready;out[1]=active;out[2]=calls;out[3]=returns;out[4]=unsigned(rc);
    return true;
}
