// One HFI consumer under g.lock. A waiter may help the worker, including
// while a VM drain owns g.lock. Never wait on a callback needing that lock.
#ifdef HES_GPU_PIPELINE
// Keep the two records addressable in the linked image for fence tests.
static HesSched::Deferred hesDeferred __attribute__((used)) {};
static HesSched::Pipeline hesPipeline __attribute__((used)) {};
static uint32_t hesAppendPlan;
static unsigned hesQueued[2][2];
extern "C" void hesGmuRetirePartial();
extern "C" bool hesGmuRoom(int pid,bool display) {
    return hesPipeline.open(hesDeferred,pid,display);
}
extern "C" bool hesGmuTracks(unsigned number) {
    return hesDeferred.page && !hesDeferred.failed && number>=hesDeferred.number &&
        number-hesDeferred.number<hesPipeline.path.count;
}
extern "C" void hesGmuPermit(unsigned number,int pid,bool display) {
    hesPipeline.allow(hesDeferred,number,pid,display);
}
extern "C" unsigned hesGmuPrior(unsigned number,uint64_t ttbr) {
    const auto &q=hesPipeline;
    return number && number==q.permit && q.open(hesDeferred,q.owner,q.display) && ttbr &&
           hesRenderer.active && hesRenderer.job.ttbr==ttbr && hesRenderer.stage==10?
           q.path.count:0;
}
extern "C" void hesGmuPlanFollow(unsigned number) { hesAppendPlan=number; }
#else
static HesSched::Deferred hesDeferred{};
#endif
static unsigned hesAsyncPlan;
extern "C" void hesGmuArm(uint32_t);
extern "C" void hesGmuWake(bool);
#ifdef HES_GMU_SINGLE_POLL
// GMU2HOST bit 0 is the HWSCHED message queue, separate from CM3 fault.
// The original HFI reader still exclusively owns CLR and all queue indices.
static uint32_t hesHfiSavedMask;
static bool hesHfiMaskSaved;
extern "C" bool hesGmuMessageIrq(bool enable) {
    constexpr unsigned reg=IGM_GMU(IGM_GMU2HOST_INTR_MASK);
    uint32_t mask=0;
    if(grd(nullptr,IGM_WIN_GMU,reg,&mask))return false;
    if(enable){
        if(hesHfiMaskSaved || (mask&0x1ffffffu)!=(~IGM_CM3_FAULT&0x1ffffffu) ||
           !hesSchedPort || hesSchedPort->fault())return false;
        hesHfiSavedMask=mask;
        hesHfiMaskSaved=true;
    }else if(!hesHfiMaskSaved)return true;
    const uint32_t wanted=enable?(mask&~1u):hesHfiSavedMask;
    if(gwr(nullptr,IGM_WIN_GMU,reg,wanted) || grd(nullptr,IGM_WIN_GMU,reg,&mask) ||
       mask!=wanted)return false;
    if(!enable)hesHfiMaskSaved=false;
    return true;
}
extern "C" int hesGmuMessageState() {
    // Boot-lifetime inhibit-cache mapping. Do not touch the MMIO trace
    // cursor, acquire locks, clear an interrupt or drain HFI from the ISR.
    const auto &w=gGmuWindows[IGM_WIN_GMU];
    constexpr unsigned reg=IGM_GMU(IGM_GMU2HOST_INTR_INFO);
    if(!w.va || reg+4>w.length)return -1;
    const uint32_t bits=*reinterpret_cast<volatile uint32_t *>(w.va+reg);
    return (bits&IGM_CM3_FAULT)?-1:int(bits&1u);
}
#endif
extern "C" uint64_t hes_async_stats[13];
extern "C" void hesGmuPlanAsync(unsigned number) { hesAsyncPlan=number; }
#ifdef HES_WS_TIMING
#ifdef HES_CLICK_DETAIL
extern "C" bool hes_click_gpu(uint64_t from,uint64_t validation,uint64_t to,unsigned *out){
    return hesGpuTimes.clicks.read(from,validation,to,out);
}
#endif
extern "C" void hesGmuTagWS(bool desktop){hesGpuTimes.desktop=desktop;}
extern "C" uint64_t hes_ws_cost_stamp(){
    return __atomic_load_n(&hesGpuTimes.pressure,__ATOMIC_ACQUIRE);
}
extern "C" uint64_t hes_ws_single_cost_stamp(){
    return __atomic_load_n(&hesGpuTimes.singleCost,__ATOMIC_ACQUIRE);
}
extern "C" void hes_ws_gpu_window(unsigned a,unsigned b,unsigned n){
    char line[96];
    if(hesGpuTimes.window(line,sizeof line,a,b,n))hes_record(line);
}
#endif
extern "C" bool hesGmuPending() { return hesDeferred.page!=nullptr; }
extern "C" int hesGmuProgress(bool join) {
    auto &d=hesDeferred;
    if(!d.page)return 1;
    if(d.failed || !hesSchedPort || gHfi.poisoned)return -1;
    const auto began=mach_absolute_time();
#ifdef HES_GPU_PIPELINE
    const auto initial=d.number;
#endif
    for(;;) {
        const auto now=mach_absolute_time();
        const auto rc=
#ifdef HES_GPU_PIPELINE
            hesPipeline.path.count>1?hesPipeline.sample(d,gHfi,*hesSchedPort,hesRenderer,now):
#endif
            d.sample(gHfi,*hesSchedPort,hesRenderer,now);
        if(rc==HesSched::Waiting){
#ifdef HES_GPU_PIPELINE
            if(!join && d.number!=initial)hesGmuRetirePartial();
#endif
            if(!join)return 0;
            IODelay(20);
            continue;
        }
        if(rc!=HesSched::Ack){
            d.failed=true;
            hesGmuResult(rc);
            hesGmuWake(false);
            return -1;
        }
        __atomic_store_n(&hesLastRetired,d.number,__ATOMIC_RELEASE);
        hesGmuWake(true);
        const auto end=mach_absolute_time();
        __atomic_fetch_add(hes_async_stats+1,1ull,__ATOMIC_RELAXED);
        __atomic_fetch_add(hes_async_stats+3,end-d.start,__ATOMIC_RELAXED);
        // A new context starts at timestamp 1. Log once, only after its
        // queue, EOP, retire event and native fence have all completed.
        static bool firstSwitch;
        if(d.ts==1 && !firstSwitch){
            firstSwitch=true;
            hes_record("MARK GMU ASYNC SWITCH DONE");
        }
#if defined(HES_BALDUR_DVFS) || defined(HES_BALDUR_DESKTOP)
        hes_gpu_retired();
#endif
#ifdef HES_GPU_PIPELINE
        if(hesPipeline.path.count>1){
            hesPipeline.advance(d);
            hesGmuArm(d.number);
            // A single IRQ may cover several retire events. Probe the new head
            // immediately, even for callers that did not request a drain.
            continue;
        }
#endif
        if(join){
            __atomic_fetch_add(hes_async_stats+2,1ull,__ATOMIC_RELAXED);
            __atomic_fetch_add(hes_async_stats+7,end-began,__ATOMIC_RELAXED);
        }
        return 1;
    }
}
