extern "C++" {
#include "../ufs/canoe_perf.h"
using hesufs::HES_THERM_COOL;
using hesufs::HES_THERM_WARM;
#if defined(HES_UI_MEMLAT) && defined(HES_DAILY_ROUTES)
extern "C" uint64_t hes_async_stats[13];
#ifdef HES_ROOT_STAGE
extern "C" void hes_click_arm(uint64_t,uint64_t);
#endif
#endif
#if defined(HES_DAILY_ROUTES) && defined(HES_ROOT_STAGE)
extern "C" { unsigned hes_fan_thermal; }
#endif
// PDP channel 0 has a single writer in HES. No I/O or queue lock is
// acquired by this worker. Firmware retains its own thermal/level limits.
#ifdef HES_C4
extern "C" void hes_c4_cancel();
extern "C" bool hes_c4_sample(bool,unsigned,unsigned *);
extern "C" void hes_c4_set_dark(bool);
extern "C" void hes_c4_deep_stats(unsigned *,unsigned *,unsigned *);
#endif
#ifdef HES_CPU_LOAD
extern "C" {
extern void *hes_processors[] __asm__("_processor_array");
void hes_cpu_ticks(void *,unsigned *) __asm__("_processor_cpu_load_info");
}
#endif
#ifdef HES_UI_POWER
extern "C" bool hes_gpu_ui_vote(unsigned);
#ifdef HES_MOTION_GPU
extern "C" uint64_t hes_gpu_busy_ticks();
extern "C" uint64_t hes_ws_cost_stamp();
#if defined(HES_UI_MEMLAT) && defined(HES_ROOT_STAGE)
extern "C" uint64_t hes_ws_single_cost_stamp();
#endif
#endif
#if defined(HES_BALDUR_DESKTOP) && !defined(HES_BALDUR_DVFS)
extern "C" {
unsigned hes_panel_gpu();
// Count the last acknowledged request at retirement, never an inferred
// running frequency. All firmware completions share the submission lock.
unsigned hes_retire_votes[5];
}
#endif
#endif
#ifdef HES_BALDUR_DVFS
extern "C" {
extern unsigned hes_panel_dark;
extern unsigned hes_dpu_counts[7];
uint64_t hes_gpu_busy_ticks();
}
#include "baldur_cpu.inc"
#endif
#if defined(HES_BALDUR_DVFS) || defined(HES_UI_MEMLAT)
namespace hesmem { static void sample(bool,bool); }
#endif
#ifdef HES_ICELAND_DVFS
extern "C" void hes_record(const char *);
#endif
#ifdef HES_EXEC_VOTE
extern "C" uint64_t hes_foreground_exec_tick;
#endif
#ifdef HES_BALANCED_DVFS
extern "C" unsigned hesPerfClass(void *) __asm__("_thread_get_perfcontrol_class");
#endif
#ifdef HES_EDGE_INPUT
extern "C" uint64_t hes_edge_input_until;
extern "C" unsigned hes_edge_input_seen,hes_panel_dark;
extern "C" int hes_current_cpu(void) __asm__("_cpu_number");
#endif
#ifdef HES_WS_OVERLAP
extern "C" bool hesBackgroundSubmit();
extern "C" unsigned hes_dpu_counts[7];
#endif
#ifdef HES_BLANK_PACE
extern "C" unsigned hes_panel_blanked;
#endif
#if defined(HES_FRAME_VOTE) || defined(HES_SYNC_PAIR)
extern "C" {
extern unsigned hes_panel_dark;
#ifdef HES_FRAME_VOTE
uint64_t hes_gpu_frame_stamp;
unsigned hes_gpu_frame_samples;
#endif
#ifdef HES_SYNC_PAIR
uint64_t hes_sync_pair_sample;
#endif
}
#endif
struct HesPerfWorker {
#ifdef HES_PANEL_WAKE
    // The display work loop only publishes a hint. The sampler owns policy.
    hesufs::Interaction panelWake{};
#endif
#if defined(HES_UI_POWER) || defined(HES_ICELAND_DVFS)
    uint64_t bootEnd=0;
#endif
#ifdef HES_UI_POWER
    unsigned gpuMode=0;
    bool gpuPending=false;
#if defined(HES_BALDUR_DVFS) || defined(HES_BALDUR_DESKTOP)
    unsigned retryAtRetire=0;
#endif
#if defined(HES_BALDUR_DESKTOP) && !defined(HES_BALDUR_DVFS)
    unsigned displayQuiet=0;
#ifdef HES_IDLE_POWER
    // The DPU confirms the lower transfer rate with both frame counters.
    // A background GPU completion can revoke the shorter GMU hint without
    // changing that physical panel state. Only the DPU owns this flag.
    unsigned steadyPanel=0,restMask=0,lowReports=0;
#ifdef HES_C4
    unsigned idleAfterRetire=0;
#endif
    uint64_t storageCheck=0;
    bool steady() const {return __atomic_load_n(&steadyPanel,__ATOMIC_ACQUIRE)!=0;}
    void panel(bool value){
#ifdef HES_C4
        if(!value){
            hes_c4_cancel();
            __atomic_store_n(&idleAfterRetire,0u,__ATOMIC_RELEASE);
        }
#endif
        const bool transition=__atomic_exchange_n(&steadyPanel,unsigned(value),__ATOMIC_ACQ_REL)!=unsigned(value);
        changed(value);
        if(transition && __atomic_load_n(&ready,__ATOMIC_ACQUIRE))kick(1);
    }
    void diskKick(){
        const auto until=__atomic_load_n(&storageCheck,__ATOMIC_ACQUIRE);
        if(until && steady() && mach_absolute_time()<until)return;
        kick();
    }
#endif
    bool quiet() const {
        return __atomic_load_n(&displayQuiet,__ATOMIC_ACQUIRE)!=0;
    }
    void changed(bool state){
        if(__atomic_exchange_n(&displayQuiet,unsigned(state),__ATOMIC_ACQ_REL)!=unsigned(state) &&
           __atomic_load_n(&ready,__ATOMIC_ACQUIRE))kick(1);
    }
#endif
#ifdef HES_BALDUR_DVFS
    unsigned gapKicks=0;
    uint64_t issuedJobs=0,retiredJobs=0;
#endif
#ifdef HES_MOTION_GPU
    // The worker has already applied all thermal, storage and panel rules.
    // Only pass on an unfulfilled increase, never a delayed downshift or
    // an extra bus-only request at the same GPU frequency.
    static bool offerEligible(unsigned target,unsigned status){
        if(status>>16)return false;
        if(target==6)return status!=0x90e;
        if(target==7)return (status&255u)<13u;
#ifdef HES_UI_MEMLAT
        const unsigned level=status&255u;
        return (target==2 || target==5) && (level==0 || level==1 || level==3 || level==7);
#else
        return false;
#endif
    }
#endif
    void gpu(unsigned target){
#ifdef HES_MOTION_GPU
        // Revoke the last offer before changing policy. A producer that
        // already accepted it serializes with hes_gpu_ui_vote under g.lock.
        // Reconcile even if we returned to the pre-offer cached mode.
        __atomic_store_n(&motionOffer,0ull,__ATOMIC_RELEASE);
        const bool reconcile=gpuPending;
#else
        constexpr bool reconcile=false;
#endif
#if defined(HES_BALDUR_DESKTOP) && !defined(HES_BALDUR_DVFS)
        // An optional idle vote must never hold a worker awake waiting for
        // a busy queue. On a miss leave the normal boot vote in effect.
        if(target==3 && !gpuMode){
            if(hes_gpu_ui_vote(3))gpuMode=3;
            else __atomic_store_n(&displayQuiet,0u,__ATOMIC_RELEASE);
            return;
        }
#endif
        gpuPending=(target!=gpuMode || reconcile) && !hes_gpu_ui_vote(target);
#ifdef HES_MOTION_GPU
        // Pack time and mode into one release so the producer cannot see
        // a newer mode with an older deadline, or consume an offer twice.
        if(gpuPending && offerEligible(target,hes_panel_gpu())){
            const auto at=mach_absolute_time();
            const auto input=__atomic_load_n(&lastInput.until,__ATOMIC_ACQUIRE);
            if(at && at<=(~0ull>>3) && (target==6 || target==7 ||
               (input && input<=at && millis(at-input)<hesufs::Interaction::duration(true,0))))
                __atomic_store_n(&motionOffer,(at<<3)|target,__ATOMIC_RELEASE);
        }
#endif
#if defined(HES_BALDUR_DVFS) || defined(HES_BALDUR_DESKTOP)
        __atomic_store_n(&retryAtRetire,unsigned(gpuPending),__ATOMIC_RELEASE);
#endif
        if(!gpuPending)gpuMode=target;
    }
#endif
    hesufs::CanoePerf perf{};
    struct Window {
        IOMemoryMap *mapping=nullptr;
        volatile unsigned *base=nullptr;
        bool open(uint64_t pa,unsigned size){
            IODeviceMemory *mem=IODeviceMemory::withRange(pa,size);
            if(!mem)return false;
            mapping=mem->map(kIOMapAnywhere|kIOMapInhibitCache);
            mem->release();
            if(!mapping || mapping->getLength()<size)return false;
            base=reinterpret_cast<volatile unsigned *>(mapping->getVirtualAddress());
            return base!=nullptr;
        }
        void close(){if(mapping)mapping->release();mapping=nullptr;base=nullptr;}
    } sram,tx,temp[2];
#if defined(HES_BALDUR_DVFS) || defined(HES_FRAME_BW)
    Window gpuss{};
    bool gpussAttempted=false;
    hesufs::baldur::GpuTemperature gpuTemp{};
#endif
#ifdef HES_FRAME_BW
    hesufs::FrameBandwidth bandwidth{};
    unsigned ddrJobs[2]{},uiTakes=0;
#ifdef HES_MOTION_GPU
    hesufs::MotionGpu motion{};
    unsigned motionJobs=0,motionSamples=0,motionHigh=0,costSamples=0;
    unsigned stepJobs=0,stepSamples=0;
#ifdef HES_UI_MEMLAT
    hesufs::MotionGpu stepLoad{};
    // Sample only on the existing worker after the 45 ms scroll pair
    // expires. A valid isolated release plus live XO0 activity plus a
    // calibrated WS completion are required. Never hold between samples.
    struct TapBurst {
        hesufs::baldur::GpuLoad load{};
        uint64_t up=0;
        unsigned samples=0;
        static bool eligible(bool usable,unsigned mode,bool boot,int peak,
                             uint64_t sinceDown,uint64_t sinceUp){
            return usable && mode==2 && !boot && peak>=0 && peak<HES_THERM_COOL+50 &&
                sinceDown<hesufs::Interaction::duration(true,0) &&
                sinceUp>=45 && sinceUp<128;
        }
        void reset(){load={};up=0;}
        bool sample(uint64_t release,uint64_t ns,uint64_t counter,int die,bool costly){
            if(!release || !counter || die<=0 || die>=620){reset();return false;}
            if(up!=release || ns<=load.stamp || ns-load.stamp>25000000ull ||
               counter<load.ticks || counter-load.ticks>1920000ull)load={};
            up=release;
            load.sample(ns,counter);
            if(!costly || !(load.heavy || load.load))return false;
            ++samples;
            return true;
        }
    } tapBurst{};
#endif
    int motionDie=0;
#endif
#ifdef HES_PERF
    uint64_t cpuComputeStart=0,gpuComputeStart=0,lastGpuBusy=0;
#endif
    unsigned uiBandwidth(unsigned mode,uint64_t now,uint64_t input,int peak,bool boot
#ifdef HES_PERF
                         ,bool sustainedCpu=false
#endif
                         ){
        const auto stamp=__atomic_load_n(&hes_gpu_frame_stamp,__ATOMIC_ACQUIRE);
        bool pressure=stamp && stamp>=input && stamp<=now && millis(now-stamp)<96;
#ifdef HES_MOTION_GPU
        const auto cost=hes_ws_cost_stamp();
        bool sameGesture=cost>=input;
#ifdef HES_UI_MEMLAT
        const bool permit=input && input<=now && budget.desktop && mode==2 && !boot &&
            !warm && !budget.cooling && peak>=0 && peak<HES_THERM_COOL &&
            !__atomic_load_n(&hes_panel_blanked,__ATOMIC_ACQUIRE) &&
            !__atomic_load_n(&hes_panel_dark,__ATOMIC_ACQUIRE) &&
            !__atomic_load_n(&storageFail,__ATOMIC_ACQUIRE);
        const auto release=__atomic_load_n(&tapUp,__ATOMIC_ACQUIRE);
        const bool lifting=input && input<=now && release && release>=input && release<=now &&
            millis(now-release)<32 && millis(now-input)<hesufs::Interaction::duration(true,0);
        const bool click=permit && lifting;
        const bool early=bandwidth.firstFrame(millis(now),millis(input),permit) || click;
        // Three temperature reads used to start only after the second
        // display latch while cooling. Sample on the existing worker,
        // without changing any thermal or clock/bandwidth thresholds.
        const bool sense=lifting && budget.cooling && (mode==1 || mode==2) &&
            budget.desktop && !boot && peak>=0 && peak<HES_THERM_WARM &&
            !__atomic_load_n(&hes_panel_blanked,__ATOMIC_ACQUIRE) &&
            !__atomic_load_n(&hes_panel_dark,__ATOMIC_ACQUIRE) &&
            !__atomic_load_n(&storageFail,__ATOMIC_ACQUIRE);
        // HID samples arrive more often than compositor completions. A
        // new packet during a confirmed scroll does not retire its cost.
        // Require a recent latch pair *before* observing the new packet.
        sameGesture|=cost<input && bandwidth.scrolling(millis(now)) && millis(input-cost)<45;
#endif
        const bool timed=cost && input && input<=now && sameGesture && cost<=now && millis(now-cost)<45 &&
                         !warm && !budget.cooling && peak>=0 && peak<HES_THERM_COOL;
        pressure|=timed;
#ifdef HES_UI_MEMLAT
        // A hot CPU and a cool GPU do not have the same headroom.
        // Look only at expensive, calibrated WindowServer jobs, never a
        // stale contact stamp or read burst. Preserve the 902 MHz gates.
        const bool stepCost=input && input<=now && cost && cost<=now &&
            sameGesture && millis(now-cost)<32 && millis(now-input)<420;
        const bool stepOK=stepCost && !warm && peak>=0 && peak<HES_THERM_COOL+50 &&
            !__atomic_load_n(&hes_panel_blanked,__ATOMIC_ACQUIRE) &&
            !__atomic_load_n(&storageFail,__ATOMIC_ACQUIRE);
        pressure|=stepOK;
        if(!stepOK)stepLoad={};
#endif
#endif
        const bool wanted=bandwidth.requested(mode,millis(now),millis(input),
            __atomic_load_n(hes_dpu_counts+4,__ATOMIC_ACQUIRE),peak,budget.desktop,boot,
            __atomic_load_n(&hes_panel_dark,__ATOMIC_ACQUIRE)!=0,pressure);
#if defined(HES_UI_MEMLAT) && defined(HES_ROOT_STAGE)
        const bool opening=!wanted && release && input && input<=release && release<=now &&
            TapBurst::eligible(budget.desktop && !warm,mode,boot,peak,millis(now-input),millis(now-release)) &&
            !__atomic_load_n(&hes_panel_blanked,__ATOMIC_ACQUIRE) &&
            !__atomic_load_n(&hes_panel_dark,__ATOMIC_ACQUIRE) &&
            !__atomic_load_n(&storageFail,__ATOMIC_ACQUIRE);
        if(!opening)tapBurst.reset();
#endif
        if(!wanted
#ifdef HES_UI_MEMLAT
           && !early && !sense
#ifdef HES_ROOT_STAGE
           && !opening
#endif
#endif
        ){
            gpuTemp.complete=0;
#ifdef HES_UI_MEMLAT
            stepLoad={};
            hesmem::sample(false,false);
#endif
#ifdef HES_MOTION_GPU
            motion={};
#endif
            return mode;
        }
        // The same read-only TSENS5 mapping used by the Baldur profile.
        if(!gpussAttempted){
            gpussAttempted=true;
            if(!gpuss.open(0x0c22e000,0x1ff))gpuss.close();
        }
        uint64_t ns=0;
        absolutetime_to_nanoseconds(now,&ns);
        const int die=gpuTemp.read(gpuss.base,ns);
#ifdef HES_UI_MEMLAT
        // A compositor animation cannot produce a pair of latches
        // before its first frame. Start TSENS during that gap. Use the
        // existing 646 MHz BW7 vote only, with no 902 or MEMLAT request.
        if(!wanted){
            stepLoad={};
            motion={};
            hesmem::sample(false,false);
#ifdef HES_ROOT_STAGE
            if(opening){
                const auto job=hes_ws_single_cost_stamp();
                const bool fresh=job>=release && job<=now && millis(now-job)<10;
                if(tapBurst.sample(release,ns,die>0 && die<620 ? hes_gpu_busy_ticks() : 0,die,fresh)){
                    ++stepSamples;
                    return 7u; // Same 826 MHz and thermal gates as a confirmed scroll.
                }
            }
#endif
            if(early && die>0 && die<650){
                ++earlySamples;
                return 5u;
            }
            return mode;
        }
#endif
#ifdef HES_MOTION_GPU
        // During deceleration require fresh execution cost or repeated
        // missed frames, plus a pair of recent latches. No extra wake.
        const auto age=millis(now-input);
        const bool recent=age<hesufs::Interaction::duration(true,0);
        const bool tail=!recent && age<780 && pressure && !budget.cooling &&
                        bandwidth.scrolling(millis(now));
        bool raised=false;
        if(((mode==2 && recent) || tail) && !warm && peak>=0 && peak<HES_THERM_COOL &&
           die>0 && die<650 && input && now>=input){
            ++motionSamples;
            if(die>motionDie)motionDie=die;
            const bool measured=timed && bandwidth.scrolling(millis(now));
            costSamples+=measured;
            raised=motion.active(ns,hes_gpu_busy_ticks(),measured);
        }else motion={};
#ifdef HES_UI_MEMLAT
        // Never wait for CPUCP on this worker. Retain the short lease
        // between independent XO0 samples, revoke it on faults or blank.
        const bool allowMemory=motion.continuous && !budget.cooling &&
            bandwidth.scrolling(millis(now)) &&
            !__atomic_load_n(&hes_panel_blanked,__ATOMIC_ACQUIRE) &&
            !__atomic_load_n(&storageFail,__ATOMIC_ACQUIRE);
        hesmem::sample(allowMemory,raised && motion.busy.load);
#endif
        // R177p uses 826 MHz at wake. HES requires confirmed movement,
        // a paired latch and recent GPU work before using this level.
        // The maximum of all eleven GPU zones and DDR must be below 62 C.
#ifdef HES_UI_MEMLAT
        if(!raised && stepOK && bandwidth.scrolling(millis(now)) && die>0 && die<620){
            if(stepLoad.active(ns,hes_gpu_busy_ticks(),true)){
                ++stepSamples;
                return 7;
            }
        }else stepLoad={};
#endif
        if(raised){
            ++motionHigh;
            tailHigh+=tail;
            return 6;
        }
#endif
        if(die<0)return mode;
        // A CPU stall or a storage burst alone never requests a faster
        // GPU. sampleFrame() needs three consecutive actual display
        // intervals with both GPU completion time and compositor waiting.
        // Require motion and independent CPU, GPU and DDR headroom too.
        if(mode==1 && pressure && !warm && !budget.cooling && peak<HES_THERM_COOL && die<650){
            __atomic_fetch_add(&hes_gpu_frame_samples,1u,__ATOMIC_RELAXED);
            return 5; // Same 646 MHz ceiling as interactive UI.
        }
#ifdef HES_PERF
        // Sustained compute parity with UniXNU-baldur: continuous XO0 busy,
        // GPU below 78 C and CPU thermal headroom unlock OPP18 (1200 MHz)
        // with BW11 (20.83 GB/s). Never override a cooling or sensor veto.
        const uint64_t busyNow=hes_gpu_busy_ticks();
        const bool gpuWork=lastGpuBusy && busyNow>lastGpuBusy && busyNow-lastGpuBusy<10000000ull;
        lastGpuBusy=busyNow;
        const bool computeOK=sustainedCpu && !boot && !warm && !budget.cooling && budget.desktop &&
            peak>=0 && peak<HES_THERM_COOL && die>0 && die<780 && gpuWork &&
            !__atomic_load_n(&hes_panel_blanked,__ATOMIC_ACQUIRE) &&
            !__atomic_load_n(&storageFail,__ATOMIC_ACQUIRE);
        if(computeOK){if(!gpuComputeStart)gpuComputeStart=now;}
        else gpuComputeStart=0;
        if(gpuComputeStart && millis(now-gpuComputeStart)>=400)return 8;
#endif
        return mode+3;
    }
#endif
#ifdef HES_BALDUR_DVFS
    uint64_t memoryWake=0;
    hesufs::Interaction copyActivity{};
    hesfreq::DesktopCpu desktopCpu{};
    hesufs::baldur::DesktopGpu desktopGpu{};
    static uint64_t nanoTime(uint64_t ticks){
        uint64_t ns=0;
        absolutetime_to_nanoseconds(ticks,&ns);
        return ns;
    }
#endif
    thread_call_t task=nullptr;
    unsigned primeLog[7]{},primeSeq=0;
    unsigned checkPrime=0;
    uint64_t primeDue=0;
    unsigned stats[7]{},scheduled=0,last=0,idle=0,previous=0;
    uint64_t rearmAt=0;
    hesufs::CanoeGovernor policy{};
#ifdef HES_ICELAND_DVFS
    hesufs::Interaction heavyActivity{};
    unsigned desired[2]{},wsReady=0,loggedFast=~0u,loggedChanges=0;
    bool warm=false;
#ifdef HES_LAUNCH_IO
    // Input writers only publish an absolute timestamp. All decisions and
    // hardware transactions stay on the serialized performance worker.
    hesufs::Interaction lastInput{};
    uint64_t observedInput=0,pendingInput=0,coolSince=0,launchUntil=0,retryAfter=0,lastThermal=0;
#ifdef HES_EXEC_VOTE
    uint64_t seenExec=0;
#if defined(HES_BALDUR_DESKTOP) && defined(HES_BALANCED_DVFS) && !defined(HES_BALDUR_DVFS)
    uint64_t readUntil=0,readRetry=0,initialExecUntil=0;
#endif
#endif
    unsigned startOps=0;
    bool burst=false;
    static uint64_t millis(uint64_t ticks){
        uint64_t ns=0;
        absolutetime_to_nanoseconds(ticks,&ns);
        return ns/1000000;
    }
#ifdef HES_BALANCED_DVFS
    using Budget=hesufs::DesktopBudget;
    Budget budget{};
    hesufs::Interaction uiRead{};
    uint64_t reportAt=0;
    unsigned samples=0,background=0,uiSamples=0,reduced=0,withdrawn=0,maxTemp=0;
#ifdef HES_UI_MEMLAT
    unsigned compositorCuts=0,earlySamples=0;
    hesufs::ForegroundReads readPressure{};
    uint64_t readExec=0;
    unsigned bulkSamples=0,bulkChanges=0;
#endif
#ifdef HES_EDGE_INPUT
    unsigned edgeSamples=0;
    unsigned submittedOn[4]{};
    uint64_t edgeDuration=0,edgeExec=0;
    // Sample the actual CPU at the successful submission hook. The
    // scheduler's preference alone says nothing about where a task ran.
    void submitted(bool ws){
        const unsigned cpu=unsigned(hes_current_cpu());
        if(cpu<8)__atomic_fetch_add(submittedOn+(ws?0:2)+(cpu>=6),1u,__ATOMIC_RELAXED);
    }
    void updateEdge(uint64_t now,uint64_t input,int peak,bool allowed,bool boot){
        if(!edgeDuration)clock_interval_to_absolutetime_interval(96,1000000,&edgeDuration);
        // A confirmed foreground exec may reach XNU after the tap has
        // expired. Give it the same brief opportunity to run on Prime.
        // No extension from reads, frame callbacks or sampling time.
        const auto stamp=edgeExec>input?edgeExec:input;
        const auto until=budget.edgeUntil(now,stamp,edgeDuration,peak,allowed,boot,
            __atomic_load_n(&hes_panel_dark,__ATOMIC_ACQUIRE)!=0);
        if(!until)edgeExec=0;
        if(until)++edgeSamples;
        if(until!=__atomic_load_n(&hes_edge_input_until,__ATOMIC_RELAXED))
            __atomic_store_n(&hes_edge_input_until,until,__ATOMIC_RELEASE);
    }
#endif
    void observeRead(){
        // Snapshot only the current submitting thread. No thread references,
        // firmware calls, worker wakeups or changes of scheduling priority.
        const auto input=__atomic_load_n(&lastInput.until,__ATOMIC_ACQUIRE);
        if(!input)return;
        const auto now=mach_absolute_time();
        if(input>now || millis(now-input)>=4000)return;
        auto thread=current_thread();
        if(thread && Budget::uiClass(hesPerfClass(thread)))uiRead.extend(now);
    }
    void reportTable(){
        unsigned top[2]{},over4=0;
        for(unsigned d=0;d<2;d++){
            const auto &cpu=perf.cpu[d];
            for(unsigned i=0;i<cpu.count;i++){
                unsigned khz=cpu.table[i].khz;
                if(khz>top[d])top[d]=khz;
                if(d && khz>4000000 && khz<=cpu.cap && khz>over4)over4=khz;
            }
        }
        char line[96];
        snprintf(line,sizeof(line),"MARK OPP top=%u/%u cap=%u/%u prime4=%u",top[0],top[1],
            perf.cpu[0].cap,perf.cpu[1].cap,over4);
        hes_record(line);
    }
    void reportBudget(uint64_t ms,int peak,Budget::Band band,bool limited){
        if(!budget.desktop)return;
        ++samples;
        background+=band==Budget::Background || band==Budget::Cooling;
        uiSamples+=band==Budget::RecentUI;
        reduced+=limited;
        withdrawn+=limited && band==Budget::Cooling;
        if(peak>int(maxTemp))maxTemp=unsigned(peak);
        if(!reportAt)reportAt=ms+10000;
        if(ms<reportAt)return;
        char line[96];
        const int used=snprintf(line,sizeof(line),"MARK DVFS ms=%u n=%u bg=%u qos=%u cut=%u off=%u pk=%u",
                 unsigned(ms),samples,background,uiSamples,reduced,withdrawn,maxTemp);
        (void)used;
#ifdef HES_UI_MEMLAT
        if(bulkSamples){
            char report[80];
            snprintf(report,sizeof(report),"MARK ROOT RATE ms=%u active=%u raised=%u",
                     unsigned(ms),bulkSamples,bulkChanges);
            hes_record(report);
            bulkSamples=bulkChanges=0;
        }
        if(compositorCuts || earlySamples){
            if(used>0 && unsigned(used)+19u<sizeof(line))
                snprintf(line+used,sizeof(line)-unsigned(used)," g%x/%x",compositorCuts,earlySamples);
            compositorCuts=earlySamples=0;
        }
#endif
        hes_record(line);
#ifdef HES_FRAME_BW
        const auto bw5=__atomic_exchange_n(ddrJobs,0u,__ATOMIC_RELAXED);
        const auto bw7=__atomic_exchange_n(ddrJobs+1,0u,__ATOMIC_RELAXED);
        const auto handed=__atomic_exchange_n(&uiTakes,0u,__ATOMIC_RELAXED);
        if(bw5 || bw7 || handed){
            snprintf(line,sizeof line,"MARK GMU DDR ms=%u 422=%u 646=%u ui=%u",unsigned(ms),bw5,bw7,handed);
            hes_record(line);
        }
#ifdef HES_MOTION_GPU
        const auto mid=__atomic_exchange_n(&stepJobs,0u,__ATOMIC_RELAXED);
        if(mid || stepSamples){
#ifdef HES_UI_MEMLAT
            snprintf(line,sizeof line,"MARK GMU STEP ms=%u active=%u ack826=%u open=%u",
                     unsigned(ms),stepSamples,mid,tapBurst.samples);
            tapBurst.samples=0;
#else
            snprintf(line,sizeof line,"MARK GMU STEP ms=%u active=%u ack826=%u",
                     unsigned(ms),stepSamples,mid);
#endif
            hes_record(line);
            stepSamples=0;
        }
        const auto bw9=__atomic_exchange_n(&motionJobs,0u,__ATOMIC_RELAXED);
        const auto takes=__atomic_exchange_n(&motionTakes,0u,__ATOMIC_RELAXED);
        if(motionSamples || bw9 || takes){
            snprintf(line,sizeof line,"MARK GMU motion ms=%u n=%u high=%u ack902=%u die=%d t%x/%x c%x",
                     unsigned(ms),motionSamples,motionHigh,bw9,motionDie,tailHigh,takes,costSamples);
            hes_record(line);
        }
        costSamples=tailHigh=motionSamples=motionHigh=0;motionDie=0;
#endif
#endif
#ifdef HES_EDGE_INPUT
        const unsigned seen=__atomic_exchange_n(&hes_edge_input_seen,0u,__ATOMIC_RELAXED);
        if(seen || edgeSamples){
            snprintf(line,sizeof line,"MARK DAILY EDGE %u %u %u",edgeSamples,seen,samples);
            hes_record(line);
        }
        unsigned cores[4];
        for(unsigned i=0;i<4;++i)
            cores[i]=__atomic_exchange_n(submittedOn+i,0u,__ATOMIC_RELAXED);
        if(cores[0] || cores[1] || cores[2] || cores[3]){
            snprintf(line,sizeof line,"MARK EDGE CPU ms=%u ws=%u/%u client=%u/%u",
                     unsigned(ms),cores[0],cores[1],cores[2],cores[3]);
            hes_record(line);
        }
        edgeSamples=0;
#endif
        reportAt=ms+10000;
        samples=background=uiSamples=reduced=withdrawn=maxTemp=0;
    }
#endif
    bool launchVote(uint64_t now,unsigned ops,int peak,bool allowed,bool boot){
        // Immediate downgrade, continuous cool interval before returning.
        if(millis(now-lastThermal)>25)coolSince=0;
        lastThermal=now;
        if(peak<0 || peak>=HES_THERM_WARM)warm=true;
        if(!warm || peak<0 || peak>HES_THERM_WARM-40)coolSince=0;
        else if(!coolSince)coolSince=now;
        else if(millis(now-coolSince)>=400){warm=false;coolSince=0;}
        auto input=__atomic_load_n(&lastInput.until,__ATOMIC_ACQUIRE);
#ifdef HES_EXEC_VOTE
#if defined(HES_BALDUR_DESKTOP) && defined(HES_BALANCED_DVFS) && !defined(HES_BALDUR_DVFS)
        // Keep the initial exec response. If either the sensors or the
        // existing cooling latch require it, cancel the rest of the forced
        // dual-cluster vote. A later cool tick cannot re-arm an old launch.
        const bool trimExec=budget.desktop && (peak<0 || peak>=HES_THERM_COOL || budget.cooling);
        if(trimExec && initialExecUntil && launchUntil>initialExecUntil)
            launchUntil=initialExecUntil;
#endif
        // The process may start after the initial touch vote has expired.
        // Never move the cooldown forward for an unconfirmed or stale exec.
        const auto execTick=__atomic_load_n(&hes_foreground_exec_tick,__ATOMIC_ACQUIRE);
        if(execTick && execTick!=seenExec && execTick<=now){
            // A drag can publish a newer sample between exec and this tick.
            // Use only input we actually observed at or before the exec.
            const auto trigger=input<=execTick?input:observedInput;
            if(!allowed || boot || !trigger || trigger>execTick || millis(execTick-trigger)>6000 ||
               millis(now-execTick)>600 || execTick<launchUntil){
                seenExec=execTick;
            }else if(now>=retryAfter){
                seenExec=execTick;
                observedInput=input;
                pendingInput=0;
#ifdef HES_EDGE_INPUT
                edgeExec=execTick;
#ifdef HES_UI_MEMLAT
                readExec=execTick; // already matched to the triggering touch
#endif
#endif
                clock_interval_to_deadline(1600,1000000,&launchUntil);
#if defined(HES_BALDUR_DESKTOP) && defined(HES_BALANCED_DVFS) && !defined(HES_BALDUR_DVFS)
                readUntil=0;
                clock_interval_to_deadline(400,1000000,&initialExecUntil);
                if(trimExec)launchUntil=initialExecUntil;
#endif
                clock_interval_to_deadline(3200,1000000,&retryAfter);
                char line[96];
                snprintf(line,sizeof(line),"MARK EXECBOOST input=%u exec=%u ms=%u warm=%u",
                         unsigned(millis(trigger)),unsigned(millis(execTick)),unsigned(millis(now)),unsigned(warm));
                hes_record(line);
                return true;
            }
        }
#if defined(HES_BALDUR_DESKTOP) && defined(HES_BALANCED_DVFS) && !defined(HES_BALDUR_DVFS)
        // A global read burst can be a page load or a slider redraw. It
        // must never spend the foreground exec's budget or block its vote.
        const bool canReadBoost=allowed && !boot && !warm && !budget.cooling && peak>=0 && peak<HES_THERM_COOL;
        if(!canReadBoost)readUntil=0;
        if(budget.desktop && now<readRetry && now>=retryAfter){
            observedInput=input;
            pendingInput=0;
            return now<readUntil;
        }
#endif
#endif
        if(!allowed || boot || now<retryAfter){
            observedInput=input;pendingInput=0;
            if(!allowed || boot)launchUntil=0;
            return now<launchUntil;
        }
        if(input && input!=observedInput && input<=now){
            observedInput=input;
            pendingInput=input;
            startOps=ops;
            burst=false;
        }
        if(!pendingInput)return false;
        if(millis(now-pendingInput)>500){pendingInput=0;return false;}
        // Discard work submitted before the first post-input sample.
        unsigned count=ops-startOps;
        if(count>=96 && (burst || demand.clusters)){
#if defined(HES_BALDUR_DESKTOP) && defined(HES_BALANCED_DVFS) && defined(HES_EXEC_VOTE) && !defined(HES_BALDUR_DVFS)
            if(budget.desktop){
                if(!canReadBoost){pendingInput=0;return false;}
                clock_interval_to_deadline(260,1000000,&readUntil);
                clock_interval_to_deadline(3200,1000000,&readRetry);
            }else
#endif
            {
#if defined(HES_BALANCED_DVFS) && defined(HES_EXEC_VOTE)
                if(warm && budget.desktop){pendingInput=0;return false;}
#endif
                clock_interval_to_deadline(1600,1000000,&launchUntil);
                clock_interval_to_deadline(3200,1000000,&retryAfter);
            }
            char line[96];
            snprintf(line,sizeof(line),"MARK LAUNCH input=%u ms=%u ops=%u busy=%u warm=%u",
                     unsigned(millis(pendingInput)),unsigned(millis(now)),count,
                     demand.clusters,unsigned(warm));
            hes_record(line);
            pendingInput=0;
            return true;
        }
        return false;
    }
#endif
    void reportVote(){
        unsigned fc=0,fastWrites=0;
#ifdef HES_PRIME_FC
        fc=unsigned(perf.fast);fastWrites=perf.fastWrites;
#endif
        if(loggedFast==fc && (loggedChanges==perf.changes ||
           (perf.changes>12 && (loggedChanges>>6)==(perf.changes>>6))))return;
        loggedFast=fc;loggedChanges=perf.changes;
        const auto &p=perf.cpu[1];
        char line[96];
        snprintf(line,sizeof(line),"MARK PDP fc=%u writes=%u sets=%u want=%u/%u get=%u/%u",
            fc,fastWrites,perf.changes,desired[0],desired[1],
            perf.cpu[0].frequency(perf.cpu[0].current),p.frequency(p.current));
        hes_record(line);
    }
#endif
#ifdef HES_CPU_LOAD
    hesufs::CpuDemand demand{};
    uint64_t nextLoad=0,watchUntil=0;
    bool watchLoad(unsigned commands,bool input){
        uint64_t now=mach_absolute_time();
#ifdef HES_BALDUR_DVFS
        if(budget.desktop && !__atomic_load_n(&hes_panel_dark,__ATOMIC_ACQUIRE) &&
           desktopCpu.prepare(perf)){
            const auto jobs=uint32_t(__atomic_load_n(&issuedJobs,__ATOMIC_ACQUIRE));
            if(copyActivity.active(now) || jobs!=desktopCpu.issued)input=true;
            if(input || commands>=8)clock_interval_to_deadline(2000,1000000,&watchUntil);
            if(now>=watchUntil){
                demand.clear();desktopCpu.stamp=0;
                desktopCpu.busy[0]=desktopCpu.busy[1]=0;
                return false;
            }
            desktopCpu.measure(now,demand);
            return true;
        }
        desktopCpu.stamp=0;
#endif
        if(input || commands>=8){
            unsigned hold=2000;
#if defined(HES_BALDUR_DESKTOP) && defined(HES_BALANCED_DVFS) && !defined(HES_BALDUR_DVFS)
            // A short background read used to buy 400 worker callbacks even
            // on a static desktop. Keep two 100 ms demand intervals. Real I/O
            // renews the observation, and touch, launch and cooling retain
            // their full window. Never shorten an existing foreground tail.
            const auto touch=__atomic_load_n(&lastInput.until,__ATOMIC_ACQUIRE);
            if(!input && budget.desktop && quiet() && !policy.hot && !warm &&
               !budget.cooling && now>=launchUntil && (!touch ||
                  (now>=touch && millis(now-touch)>=4000)))hold=220;
#endif
            uint64_t until=0;
            clock_interval_to_deadline(hold,1000000,&until);
            if(until>watchUntil)watchUntil=until;
        }
        if(now>=watchUntil){demand.clear();nextLoad=0;return false;}
        if(now>=nextLoad){
            clock_interval_to_deadline(100,1000000,&nextLoad);
            demand.sample([](unsigned i,hesufs::CpuDemand::Sample &out){
                auto p=__atomic_load_n(&hes_processors[i],__ATOMIC_ACQUIRE);
                if(!p)return false;
                unsigned ticks[4]{};
                hes_cpu_ticks(p,ticks);
                out={ticks[0]+ticks[1]+ticks[3],ticks[2]};
                return true;
            });
        }
        return true;
    }
#endif
#ifdef HES_INTERACTIVE_CPU
    hesufs::Interaction activity{},lightActivity{};
    unsigned ready=0;
#ifdef HES_UI_MEMLAT
    uint64_t tapDown=0,tapUp=0;
#ifdef HES_DAILY_ROUTES
    // Owned by the input writer until tapUp publishes this release.
    unsigned tapBase[3]{};
    uint64_t tapStats[3]{};
    uint64_t tapPolicy=0;
    void publishPolicy(uint64_t now,int peak,bool trimmed,unsigned target){
        const auto up=__atomic_load_n(&tapUp,__ATOMIC_ACQUIRE);
        if(!up || up>now || millis(now-up)>250)return;
        // One atomic snapshot of the sampler's observations. Never issue
        // a thermal or SCMI transaction on the input or display path.
        const unsigned flags=unsigned(budget.cooling)|(unsigned(warm)<<1)|
            (unsigned(policy.hot)<<2)|(unsigned(trimmed)<<3)|(unsigned(policy.boosted)<<4)|
            (unsigned(gpuPending)<<5)|(unsigned(!perf.error)<<6);
        const uint64_t little=__atomic_load_n(stats+3,__ATOMIC_RELAXED)/1000;
        const uint64_t primeKhz=__atomic_load_n(stats+4,__ATOMIC_RELAXED)/1000;
        const uint64_t value=(millis(now)<<48)|(uint64_t(target&7)<<44)|
            ((primeKhz&8191)<<31)|((little&8191)<<18)|(uint64_t(flags)<<11)|
            (peak>0 && peak<1500?unsigned(peak):0x7ffu);
        __atomic_store_n(&tapPolicy,value,__ATOMIC_RELEASE);
    }
#endif
    // Pull the existing serialized worker forward on the two edges of a
    // click. A busy worker is not a reason to wait another full 5 ms
    // before it notices the initial input. No mailbox access on the HID loop.
    void promptSample(){
        if(!task || !__atomic_load_n(&ready,__ATOMIC_ACQUIRE))return;
        __atomic_store_n(&scheduled,1u,__ATOMIC_RELEASE);
        uint64_t at=0;
        clock_interval_to_deadline(25,1000,&at);
        thread_call_enter_delayed(task,at);
    }
    void touchPhase(unsigned was,unsigned down){
        // Only a successfully published, uninterrupted single-tip click.
        // A continuation after filtering is motion. A second tip, a hold,
        // a cancelled click or a newer input cannot renew the window.
        if(was && down && !__atomic_load_n(&tapDown,__ATOMIC_ACQUIRE) &&
           !__atomic_load_n(&tapUp,__ATOMIC_ACQUIRE))return;
        const auto input=__atomic_load_n(&lastInput.until,__ATOMIC_ACQUIRE);
        const auto start=__atomic_exchange_n(&tapDown,!was && down==1?input:0ull,__ATOMIC_ACQ_REL);
        __atomic_store_n(&tapUp,0ull,__ATOMIC_RELEASE);
        if(down || was!=1 || !start || start!=input ||
           !__atomic_load_n(&ready,__ATOMIC_ACQUIRE) ||
           __atomic_load_n(&hes_panel_blanked,__ATOMIC_ACQUIRE) ||
           __atomic_load_n(&hes_panel_dark,__ATOMIC_ACQUIRE) ||
           __atomic_load_n(&storageFail,__ATOMIC_ACQUIRE))return;
        const auto now=mach_absolute_time();
        if(now<=start || millis(now-start)>=hesufs::Interaction::duration(true,0))return;
#ifdef HES_DAILY_ROUTES
#ifdef HES_ROOT_STAGE
        uint64_t unit=0;
        nanoseconds_to_absolutetime(250000,&unit);
        hes_click_arm(now,unit);
#endif
        __atomic_store_n(&tapPolicy,0ull,__ATOMIC_RELAXED);
        __atomic_store_n(tapBase,unsigned(millis(now-start)),__ATOMIC_RELAXED);
        __atomic_store_n(tapBase+1,__atomic_load_n(&canoeIO.submittedCommands,__ATOMIC_RELAXED),__ATOMIC_RELAXED);
        __atomic_store_n(tapBase+2,__atomic_load_n(&storageReads,__ATOMIC_RELAXED),__ATOMIC_RELAXED);
        for(unsigned i=0;i<3;i++)__atomic_store_n(tapStats+i,
            __atomic_load_n(hes_async_stats+(i==2?8u:i+4u),__ATOMIC_RELAXED),__ATOMIC_RELAXED);
#endif
        __atomic_store_n(&tapUp,now,__ATOMIC_RELEASE);
        promptSample();
    }
#endif
    void hint(bool touch,unsigned gpu,bool isolated=false){
#ifdef HES_BLANK_PACE
        if(__atomic_load_n(&hes_panel_blanked,__ATOMIC_ACQUIRE))return;
#endif
        unsigned ms=activity.duration(touch,gpu);
        if(!ms || !__atomic_load_n(&ready,__ATOMIC_ACQUIRE))return;
#ifdef HES_C4
        if(steady())hes_c4_cancel();
#endif
        if(isolated && !touch && gpu==35)ms=32;
#if defined(HES_BALDUR_DESKTOP) && !defined(HES_BALDUR_DVFS)
        if(quiet())__atomic_store_n(&displayQuiet,0u,__ATOMIC_RELEASE);
#endif
        uint64_t end=0;
        clock_interval_to_deadline(ms,1000000,&end);
#ifdef HES_ICELAND_DVFS
#ifdef HES_LAUNCH_IO
#ifdef HES_UI_MEMLAT
        bool fresh=false;
        if(touch){
            const auto now=mach_absolute_time();
            const auto prior=__atomic_load_n(&lastInput.until,__ATOMIC_ACQUIRE);
            fresh=!prior || (now>prior && millis(now-prior)>=160);
            lastInput.extend(now);
        }
#else
        if(touch)lastInput.extend(mach_absolute_time());
#endif
#endif
        if(!touch && gpu>=55)heavyActivity.extend(end);
#endif
        (touch || gpu>=55 ? activity : lightActivity).extend(end);
#ifdef HES_UI_MEMLAT
        if(fresh && !__atomic_load_n(&hes_panel_dark,__ATOMIC_ACQUIRE) &&
           !__atomic_load_n(&storageFail,__ATOMIC_ACQUIRE)){promptSample();return;}
#endif
        // Move reports and GPU hints never reschedule a pending sample.
        kick(touch ? 1u : policy.sampleMs);
    }
#endif
    unsigned read(unsigned off){
        unsigned v=sram.base[(256+off)/4];
        __asm__ volatile("dsb ld" ::: "memory");return v;
    }
    void write(unsigned off,unsigned v){sram.base[(256+off)/4]=v;}
    void ring(){
        __asm__ volatile("dsb sy" ::: "memory");
        tx.base[0x104/4]=1;
        __asm__ volatile("dsb sy" ::: "memory");
    }
    void delay(unsigned us){if(us>=1000)IOSleep((us+999)/1000);else IODelay(us);}
#ifdef HES_PRIME_FC
    Window primeTx{};
    bool openPrime(){
        if(primeTx.open(0x1a980000,0x300))return true;
        primeTx.close();return false;
    }
    void setPrime(unsigned code){
        primeTx.base[0x118/4]=code;
        __asm__ volatile("dsb sy" ::: "memory");
        primeTx.base[0x11c/4]=15;
        __asm__ volatile("dsb sy" ::: "memory");
    }
    void closePrime(){primeTx.close();}
#endif
    int temperature(){
        int peak=-1000;
        for(unsigned d=0;d<2;d++){
            int domain=-1000;
            for(unsigned i=0;i<(d?4u:12u);i++){
                unsigned raw=temp[d].base[0xa0/4+i];
                if(raw==~0u || !(raw&(1u<<21)))continue;
                int t=int((raw&4095)^2048)-2048;
                if(t>domain)domain=t;
            }
            if(domain<0)return -1000;
            if(domain>peak)peak=domain;
        }
        return peak;
    }
#ifdef HES_PANEL
    uint64_t lastSample=0;
    unsigned prime[2]{};
#endif
    void report(unsigned target,int peak){
        const auto &p=perf.cpu[1];
        // Publish only on a fresh SCMI response or a mode transition.
        if(p.reads!=__atomic_load_n(primeLog+6,__ATOMIC_RELAXED) ||
           target!=__atomic_load_n(stats+2,__ATOMIC_RELAXED)){
            __atomic_add_fetch(&primeSeq,1u,__ATOMIC_ACQ_REL);
            unsigned v[]={p.attributes,p.selected,p.ceiling,p.requested,p.current,p.frequency(p.current)};
            for(unsigned j=0;j<6;j++)__atomic_store_n(primeLog+j,v[j],__ATOMIC_RELAXED);
            __atomic_store_n(primeLog+6,p.reads,__ATOMIC_RELEASE);
            __atomic_add_fetch(&primeSeq,1u,__ATOMIC_RELEASE);
        }
        unsigned values[]={perf.version,perf.error,target,perf.cpu[0].frequency(perf.cpu[0].current),
            perf.cpu[1].frequency(perf.cpu[1].current),perf.changes,unsigned(peak)};
        for(unsigned j=0;j<7;j++)__atomic_store_n(stats+j,values[j],__ATOMIC_RELEASE);
#ifdef HES_PANEL
        __atomic_store_n(prime,perf.cpu[1].selected,__ATOMIC_RELEASE);
        __atomic_store_n(prime+1,perf.cpu[1].ceiling,__ATOMIC_RELEASE);
        __atomic_store_n(&lastSample,mach_absolute_time(),__ATOMIC_RELEASE);
#endif
    }
    void stop(){
#ifdef HES_C4
        hes_c4_cancel();
#endif
#if defined(HES_BALDUR_DVFS) || defined(HES_UI_MEMLAT)
        hesmem::sample(false,false);
#endif
#ifdef HES_BALDUR_DVFS
        desktopGpu={};
#endif
#if defined(HES_BALDUR_DVFS) || defined(HES_FRAME_BW)
        gpuss.close();
        gpussAttempted=false;
        gpuTemp={};
#endif
#ifdef HES_FRAME_BW
        bandwidth={};
#endif
#ifdef HES_EDGE_INPUT
        __atomic_store_n(&hes_edge_input_until,0ull,__ATOMIC_RELEASE);
#endif
#ifdef HES_PRIME_FC
        closePrime();
#endif
        sram.close();tx.close();temp[0].close();temp[1].close();
        // Leave scheduled set. No retry on a mailbox of uncertain ownership.
    }
    void kick(unsigned delayMs=hesufs::CanoeGovernor::sampleMs){
        if(!task ||
           __atomic_exchange_n(&scheduled,1u,__ATOMIC_ACQ_REL))return;
        scheduleSample(delayMs);
    }
    void scheduleSample(unsigned delayMs=hesufs::CanoeGovernor::sampleMs){
        uint64_t end=0;clock_interval_to_deadline(delayMs,1000000,&end);
        thread_call_enter_delayed(task,end);
    }
    void sample(){
#ifdef HES_UI_POWER
        if(perf.error){
            gpu(0);
            if(gpuPending)scheduleSample(50);
            return;
        }
#endif
        if(!sram.base){
            if(!sram.open(0x81f08000,512) || !tx.open(0x19980000,768) ||
               !temp[0].open(0xc22a000,512) || !temp[1].open(0xc22c000,512))perf.fail(12);
            else perf.probe(*this);
            if(perf.error){report(0,-1000);stop();return;}
#ifdef HES_BALANCED_DVFS
            reportTable();
#endif
        }
#if defined(HES_BALDUR_DESKTOP) && !defined(HES_BALDUR_DVFS)
        const bool quietAtStart=quiet();
#ifdef HES_IDLE_POWER
        const bool stillAtStart=steady();
        const bool sparse=__atomic_exchange_n(&storageCheck,0ull,__ATOMIC_ACQ_REL)!=0;
#endif
#endif
        unsigned ops=__atomic_load_n(&canoeIO.submittedCommands,__ATOMIC_ACQUIRE);
        unsigned delta=ops-last;last=ops;
#ifdef HES_IDLE_POWER
        // Never mistake a coalesced background interval for a 5 ms burst.
        if(sparse)delta=0;
#endif
        idle=delta?0:idle+1;
        int peak=temperature();
#if defined(HES_DAILY_ROUTES) && defined(HES_ROOT_STAGE)
        // One writer. Reuse both validated TSENS domains with a freshness
        // counter and explicit invalid samples. Never wait here for SPMI.
        static unsigned sequence;
        const unsigned sample=(++sequence<<12) | (peak>=0 && peak<=1250 ? unsigned(peak+1) : 0u);
        __atomic_store_n(&hes_fan_thermal,sample,__ATOMIC_RELEASE);
#endif
        if(policy.inhibit(peak))clock_interval_to_deadline(policy.rearmMs,1000000,&rearmAt);
        bool interactive=false,light=false;
#ifdef HES_INTERACTIVE_CPU
        const auto now=mach_absolute_time();
        interactive=activity.active(now);
        light=lightActivity.active(now);
#ifdef HES_BLANK_PACE
        const bool blanked=__atomic_load_n(&hes_panel_blanked,__ATOMIC_ACQUIRE);
        if(blanked)interactive=light=false;
#endif
#endif
        bool watching=false;
#ifdef HES_CPU_LOAD
#if defined(HES_UI_POWER) || defined(HES_ICELAND_DVFS)
        if(!bootEnd)clock_interval_to_deadline(25000,1000000,&bootEnd);
        const bool boot=now<bootEnd;
        watching=watchLoad(delta,interactive || light || boot);
        const bool touchOrHeavy=interactive;
        interactive=interactive || boot;
#else
        watching=watchLoad(delta,interactive);
        interactive=interactive || demand.raised;
#endif
#endif
        unsigned mode=policy.select(delta,peak,__atomic_load_n(&storageFail,__ATOMIC_ACQUIRE)!=0,
                                    !rearmAt || mach_absolute_time()>=rearmAt,interactive,light);
#if defined(HES_UI_POWER) || defined(HES_ICELAND_DVFS)
        // Modes 4/5 request only one CPU domain. Heat, sensor loss and
        // storage failure always override boot, UI and sampled demand.
        const bool allowed=!policy.hot && !__atomic_load_n(&storageFail,__ATOMIC_ACQUIRE);
        if(!allowed)mode=0;
        else if(!mode && demand.clusters)
            mode=demand.clusters==3?1u:demand.clusters==1?4u:5u;
        else if(mode==3 && demand.clusters)mode=1;
#endif
#ifdef HES_ICELAND_DVFS
#ifdef HES_LAUNCH_IO
        if(pendingInput && delta>=16)burst=true;
        const bool launch=launchVote(now,ops,peak,allowed,boot);
        if(launch)mode=1;
        const bool highCpu=launch || heavyActivity.active(now);
#else
        const bool highCpu=heavyActivity.active(now);
        if(peak>=HES_THERM_WARM)warm=true;
        else if(peak<=HES_THERM_WARM-40)warm=false;
#endif
#ifdef HES_BALANCED_DVFS
        const auto nowMs=millis(now);
        const auto input=__atomic_load_n(&lastInput.until,__ATOMIC_ACQUIRE);
        const auto recent=__atomic_load_n(&uiRead.until,__ATOMIC_ACQUIRE);
#ifdef HES_PERF
        // Real CPU utilization on both clusters (never a synthetic UI or
        // benchmark hook) unlocks the full-capacity compute band after 400 ms.
        const bool cpuCompute=allowed && budget.desktop && !boot && !launch &&
            (demand.clusters || policy.boosted) && peak>=0 && peak<HES_THERM_COOL;
        if(cpuCompute){if(!cpuComputeStart)cpuComputeStart=now;}
        else cpuComputeStart=0;
        const bool sustainedCpu=cpuComputeStart && millis(now-cpuComputeStart)>=400;
#endif
        const auto band=budget.sample(nowMs,peak,
            __atomic_load_n(&hes_dock_snapshot[0],__ATOMIC_ACQUIRE)!=0,boot,launch,
            input && input<=now?millis(input):0,
            recent>=input && recent<=now?millis(recent):0
#ifdef HES_PERF
            ,sustainedCpu
#endif
            );
#ifdef HES_UI_MEMLAT
        // Completed root/table pages from both real read paths. The
        // optional panel-only recent-LBA sampler is absent on daily builds.
        const auto pagesNow=__atomic_load_n(&storageReads,__ATOMIC_RELAXED);
        const bool reading=readPressure.sample(nowMs,pagesNow,input<=now?millis(input):0,
            millis(readExec),peak,allowed && !boot && budget.desktop &&
            !blanked && !__atomic_load_n(&hes_panel_dark,__ATOMIC_ACQUIRE),warm);
        if(reading){++bulkSamples;watching=true;}
#endif
#ifdef HES_BALDUR_DVFS
        unsigned desktopKhz[2]{};
        const bool adaptive=desktopCpu.ready && budget.desktop && !boot;
        if(adaptive){
            const bool dark=__atomic_load_n(&hes_panel_dark,__ATOMIC_ACQUIRE);
            desktopCpu.select(perf,nowMs,input && input<=now?millis(input):0,
                uint32_t(__atomic_load_n(&issuedJobs,__ATOMIC_ACQUIRE)),
                __atomic_load_n(hes_dpu_counts+4,__ATOMIC_ACQUIRE),peak,
                warm || budget.cooling,dark || !allowed || !watching,desktopKhz);
        }
#endif
#ifdef HES_EDGE_INPUT
        updateEdge(now,input,peak,allowed,boot);
#endif
        bool limited=false;
#ifdef HES_UI_MEMLAT
        // No new clock votes or thermal overrides. Use only confirmed
        // display work and calibrated WS completion costs. Never trim a
        // launch, the UFS burst floor or a cold input response here.
        const auto costStamp=hes_ws_cost_stamp();
        const auto lifted=__atomic_load_n(&tapUp,__ATOMIC_ACQUIRE);
        const bool trimPrime=bandwidth.compositor.trimPrime(nowMs,
            lifted && lifted>=input && lifted<=now?millis(lifted):0,
            costStamp && costStamp<=now?millis(costStamp):0);
        const bool trimCompositor=bandwidth.compositor.bound(
            nowMs,input && input<=now?millis(input):0,
            costStamp && costStamp<=now?millis(costStamp):0,
            __atomic_load_n(hes_dpu_counts+4,__ATOMIC_ACQUIRE),
            allowed && !boot && !launch && !policy.boosted && !blanked &&
            budget.desktop && budget.cooling && band==Budget::Interactive &&
            !__atomic_load_n(&hes_panel_dark,__ATOMIC_ACQUIRE));
        bool compositorCut=false;
#endif
#ifdef HES_IDLE_POWER
        // No changes while booting, launching an app, handling input or
        // scanning new frames. Cooling and a storage veto still take priority.
        const bool resting=stillAtStart && steady() && budget.desktop && !boot &&
#ifdef HES_UI_MEMLAT
            !reading &&
#endif
            !interactive && !light && !launch && !policy.boosted &&
            (band==Budget::Background || band==Budget::Cooling) &&
            (!input || (now>=input && millis(now-input)>=1500)) &&
            (!recent || (now>=recent && millis(now-recent)>=250));
        unsigned nextRest=0;
#endif
#endif
        unsigned changeMask=0;
        for(unsigned d=0;d<2;d++){
            const bool busy=policy.boosted || (demand.clusters&(1u<<d));
            unsigned f=allowed?policy.floor(d,perf.cpu[d].cap,boot,busy,touchOrHeavy,
                                             highCpu,light,warm
#ifdef HES_PERF
                                             ,sustainedCpu
#endif
                                             ):0;
#ifdef HES_BALDUR_DVFS
            if(adaptive && allowed && !policy.boosted){
                const unsigned maxKhz=warm?policy.khz(1,d):(d?3250000u:3000000u);
                f=desktopKhz[d]<maxKhz?desktopKhz[d]:maxKhz;
            }
#endif
#ifdef HES_BALANCED_DVFS
#if defined(HES_EDGE_INPUT) && defined(HES_BALDUR_DESKTOP) && !defined(HES_BALDUR_DVFS)
            unsigned capped=budget.edgeFloor(band,d,f,busy,boot,launch,quiet());
#ifdef HES_MOTION_GPU
            if(band==Budget::Interactive && input && input<=now && budget.desktop &&
               !__atomic_load_n(&hes_panel_dark,__ATOMIC_ACQUIRE)){
                capped=bandwidth.scrollFloor(d,capped,nowMs,millis(input),budget.cooling,
                                              boot || launch || policy.boosted);
#ifdef HES_UI_MEMLAT
                if(trimCompositor && (!d || trimPrime)){
                    const unsigned trimmed=bandwidth.compositor.trim(d,capped);
                    compositorCut|=trimmed<capped;
                    capped=trimmed;
                }
#endif
            }
#endif
#else
            const unsigned capped=Budget::clamp(band,d,f);
#endif
            limited|=capped<f;
            f=capped;
#ifdef HES_UI_MEMLAT
            if(reading && !trimCompositor){
                const unsigned floor=hesufs::ForegroundReads::floor(d,budget.cooling);
                if(f<floor){f=floor;++bulkChanges;}
            }
#endif
#endif
#ifdef HES_BLANK_PACE
            if(blanked && !boot)f=0;
#endif
#ifdef HES_IDLE_POWER
            const unsigned bit=1u<<d;
            const auto &domain=perf.cpu[d];
            // A thermal veto must never raise a parked domain. If the
            // firmware changes its own level, update() relinquishes it.
            if(!f && ((resting && allowed && !busy) || (!allowed && domain.lowered)))
                nextRest|=bit;
            if(f!=desired[d] || ((restMask^nextRest)&bit) ||
               (!f && domain.owned && !domain.lowered))changeMask|=bit;
#else
            if(f!=desired[d] || (!f && perf.cpu[d].owned))changeMask|=1u<<d;
#endif
            desired[d]=f;
        }
#ifdef HES_BALANCED_DVFS
#ifdef HES_UI_MEMLAT
        compositorCuts+=compositorCut;
#endif
        if(!desired[0] && !desired[1])mode=0;
        reportBudget(nowMs,peak,band,limited);
#endif
        if(changeMask){
#else
        if(mode!=previous || (!mode && (perf.cpu[0].owned || perf.cpu[1].owned))){
#endif
            const auto before=perf.changes;
#ifdef HES_ICELAND_DVFS
#ifdef HES_IDLE_POWER
            perf.applyTargets(*this,desired,changeMask,nextRest);
            if(!perf.error && restMask!=nextRest && lowReports<12){
                const auto &e=perf.cpu[0],&p=perf.cpu[1];
                char line[96];
                snprintf(line,sizeof line,"MARK OPP idle ms=%u mask=%u khz=%u/%u pk=%d",
                    unsigned(nowMs),unsigned(e.lowered)+2*unsigned(p.lowered),
                    e.frequency(e.current),p.frequency(p.current),peak);
                ++lowReports;
                hes_record(line);
            }
            restMask=nextRest;
#else
            perf.applyTargets(*this,desired,changeMask);
#endif
            if(changeMask&2u){
#else
            perf.apply(*this,mode);
#endif
            const auto &prime=perf.cpu[1];
            checkPrime=(!perf.error && perf.changes!=before && prime.selected &&
                        prime.frequency(prime.current)!=prime.selected)?4u:0u;
            primeDue=0;
#ifdef HES_ICELAND_DVFS
            }
#endif
        }else if(checkPrime && mach_absolute_time()>=primeDue){
            // Read on the next sample, then at most three times one second apart.
            // Do not extend worker lifetime, reclaim ownership or repeat SET.
            const auto &prime=perf.cpu[1];
            if(!perf.get(*this,1) || prime.frequency(prime.current)==prime.selected)
                checkPrime=0;
            else if(--checkPrime)clock_interval_to_deadline(1000,1000000,&primeDue);
        }
#ifdef HES_ICELAND_DVFS
        reportVote();
#endif
#ifdef HES_UI_POWER
#ifdef HES_ICELAND_DVFS
        // Do not send a UI command during early HFI initialization.
        const bool canVote=allowed && !perf.error && __atomic_load_n(&wsReady,__ATOMIC_ACQUIRE);
        unsigned target=!canVote ? 0u : touchOrHeavy && !warm ? 2u : (touchOrHeavy || light || boot) ? 1u : 0u;
#ifdef HES_PANEL_WAKE
        // R175s uses one 1600 ms compositor window. Use the HES UI
        // levels (646/422 MHz) and existing thermal / storage interlocks.
        if(panelWake.active(now)){
            watching=true;
            if(canVote && peak>=0 && peak<HES_THERM_WARM){
                const unsigned floor=peak<HES_THERM_COOL && !warm ? 2u : 1u;
                if(target<floor)target=floor;
            }
        }
#endif
#ifdef HES_SYNC_PAIR
        // A display readback may reuse a fresh sample. With the balanced
        // governor it cannot schedule work, prolong a vote or raise a floor.
        bool copyActive=target && (touchOrHeavy || light);
#ifdef HES_BALDUR_DVFS
        copyActive=copyActive || copyActivity.active(now);
        watching=watching || copyActive;
#elif !defined(HES_FRAME_VOTE)
        copyActive=watching || interactive || light;
#endif
        const bool pair=canVote && copyActive &&
            !boot && !warm && budget.desktop && !budget.cooling && peak>=0 && peak<HES_THERM_COOL+50 &&
            !__atomic_load_n(&hes_panel_dark,__ATOMIC_ACQUIRE);
        __atomic_store_n(&hes_sync_pair_sample,pair?now:0ull,__ATOMIC_RELEASE);
#endif
#ifdef HES_FRAME_BW
        target=uiBandwidth(target,now,input,peak,boot
#ifdef HES_PERF
                          ,sustainedCpu
#endif
                          );
#elif defined(HES_FRAME_VOTE)
        // Only lift an existing light UI vote. No new timer, CPU floor,
        // clock level or firmware access from a display callback.
        if(target==1 && light && !boot && !warm && budget.desktop && !budget.cooling &&
           peak>=0 && peak<HES_THERM_COOL && !__atomic_load_n(&hes_panel_dark,__ATOMIC_ACQUIRE)){
            const auto stamp=__atomic_load_n(&hes_gpu_frame_stamp,__ATOMIC_ACQUIRE);
            if(stamp && stamp<=now && millis(now-stamp)<96){
                target=2;
                __atomic_fetch_add(&hes_gpu_frame_samples,1u,__ATOMIC_RELAXED);
            }
        }
#endif
#ifdef HES_BALDUR_DVFS
        // Only read TSENS5 status after WindowServer is online. The same
        // worker owns DCVS. Keep the existing thermal and storage limits.
        const bool lit=!__atomic_load_n(&hes_panel_dark,__ATOMIC_ACQUIRE);
        const bool eligible=lit && canVote && budget.desktop && !boot &&
                            !warm && !budget.cooling && peak>=0 && peak<HES_THERM_COOL;
        if(eligible && !gpussAttempted){
            gpussAttempted=true;
            if(!gpuss.open(0x0c22e000,0x1ff))gpuss.close();
        }
        const auto nowNs=nanoTime(now);
        const int die=eligible?gpuTemp.read(gpuss.base,nowNs):-1;
        if(!eligible)gpuTemp.complete=0;
        const auto kicks=__atomic_exchange_n(&gapKicks,0u,__ATOMIC_ACQ_REL);
        const auto done=__atomic_load_n(&retiredJobs,__ATOMIC_ACQUIRE);
        const auto posted=__atomic_load_n(&issuedJobs,__ATOMIC_ACQUIRE);
        const auto wake=__atomic_load_n(&panelWake.until,__ATOMIC_ACQUIRE);
        const auto ticks=eligible?hes_gpu_busy_ticks():0;
        const auto floor=desktopGpu.update(nowNs,nanoTime(input),nanoTime(wake),kicks,
                                          posted,done,eligible,die>=0 && die<650,ticks);
        const bool memoryOK=eligible && die>=0 && ticks && desktopGpu.busy.stamp;
        const bool firstWake=wake>now && wake!=memoryWake;
        if(memoryOK && firstWake)memoryWake=wake;
        hesmem::sample(memoryOK,desktopGpu.busy.load || firstWake);
        if(!lit)target=0;
        if(floor && die>=0 && floor>target)target=floor;
        watching=watching || floor!=0;
#endif
#ifdef HES_PERF
#if defined(HES_UI_MEMLAT) || defined(HES_BALDUR_DVFS)
        // Keep the SCMI MEMLAT floor renewed while sustained compute holds
        // OPP18/BW11; sensor loss and blanking still revoke it immediately.
        if(target==8 && !warm && !budget.cooling &&
           !__atomic_load_n(&storageFail,__ATOMIC_ACQUIRE))hesmem::sample(true,true);
#endif
#endif
#if defined(HES_BALDUR_DESKTOP) && !defined(HES_BALDUR_DVFS)
        // Only enter from the acknowledged normal level. Retire, input,
        // panel activity and fault handling always take precedence.
        if(!target && canVote && budget.desktop && !boot && !launch &&
           !gpuPending && (gpuMode==0 || gpuMode==3) && quietAtStart && quiet())
            target=3;
#endif
        gpu(target);
#else
        gpu(!allowed || perf.error ? 0u : touchOrHeavy ? 2u : (light || boot) ? 1u : 0u);
#endif
        watching=watching || gpuPending;
        if(perf.error && gpuPending)scheduleSample(50);
#endif
        previous=mode;
        report(mode,peak);
#if defined(HES_UI_MEMLAT) && defined(HES_DAILY_ROUTES)
        publishPolicy(now,peak,compositorCut,target);
#endif
        if(perf.error){stop();return;}
#ifdef HES_IDLE_POWER
        const bool parked=resting && restMask==3 && perf.cpu[0].lowered && perf.cpu[1].lowered &&
            !gpuPending && (gpuMode==0 || gpuMode==3) && !checkPrime && !policy.hot &&
            !panelWake.active(now) && allowed && steady();
#ifdef HES_C4
        // An isolated job can consume the GPU hint without the panel
        // ever leaving 60 Hz. Retry once after a real retire. Never
        // poll on a busy channel or retry a rejected idle request here.
        if(parked && !quietAtStart && !quiet() && !gpuMode &&
           __atomic_exchange_n(&idleAfterRetire,0u,__ATOMIC_ACQ_REL) && steady())
            changed(true);
        const bool isDark=__atomic_load_n(&hes_panel_dark,__ATOMIC_ACQUIRE)!=0;
        hes_c4_set_dark(isDark);
        const bool c4Rest=parked || (isDark && !perf.error && !gpuPending && allowed);
        static bool lastDarkSent;
        unsigned stat[5]{};
        if(hes_c4_sample(c4Rest,nowMs,stat)){
            char line[96];
            snprintf(line,sizeof line,"MARK C4 ms=%u sgi=%x mask=%x in=%u out=%u err=%d",
                     unsigned(nowMs),stat[0],stat[1],stat[2],stat[3],int(stat[4]));
            hes_record(line);
            unsigned dIn=0,dOut=0,dOk=0;
            hes_c4_deep_stats(&dIn,&dOut,&dOk);
            snprintf(line,sizeof line,"MARK DEEPSLEEP dark=%u allowed=%u in=%u out=%u",
                     unsigned(isDark),dOk,dIn,dOut);
            hes_record(line);
            lastDarkSent=isDark;
        }else if(isDark!=lastDarkSent){
            lastDarkSent=isDark;
            unsigned dIn=0,dOut=0,dOk=0;
            hes_c4_deep_stats(&dIn,&dOut,&dOk);
            char line[80];
            snprintf(line,sizeof line,"MARK DEEPSLEEP dark=%u allowed=%u in=%u out=%u",
                     unsigned(isDark),dOk,dIn,dOut);
            hes_record(line);
        }
        // A touch or a new scanout may have arrived during the initial
        // capability query. Do not re-arm over its cancellation.
        if(parked && !isDark && (!steady() || activity.active(mach_absolute_time()) ||
                     lightActivity.active(mach_absolute_time())))hes_c4_cancel();
#endif
        if(parked){
            // No idle polling timer. Consolidate disk-only wakeups after
            // both low OPPs have been read back. HID and display callbacks
            // always use kick() directly and bypass this observation period.
            uint64_t until=0;
            clock_interval_to_deadline(80,1000000,&until);
            __atomic_store_n(&storageCheck,until,__ATOMIC_RELEASE);
            watchUntil=nextLoad=0;
            demand.clear();
        }
        const bool released=(!perf.cpu[0].owned || perf.cpu[0].lowered) &&
                            (!perf.cpu[1].owned || perf.cpu[1].lowered);
        if(parked || (idle && !watching && !interactive && !light && released)){
#else
        if(idle && !watching && !interactive && !light && !perf.cpu[0].owned && !perf.cpu[1].owned){
#endif
            __atomic_exchange_n(&scheduled,0u,__ATOMIC_ACQ_REL);
#ifdef HES_IDLE_POWER
            if(steady()!=stillAtStart)kick(1);
#endif
#if defined(HES_BALDUR_DESKTOP) && !defined(HES_BALDUR_DVFS)
            if(quiet()!=quietAtStart)kick(1);
#endif
#ifdef HES_BALDUR_DVFS
            if(__atomic_load_n(&issuedJobs,__ATOMIC_ACQUIRE)!=posted)kick(1);
            if(copyActivity.active(mach_absolute_time()))kick(1);
#endif
#ifdef HES_PANEL_WAKE
            if(panelWake.active(mach_absolute_time()))kick(1);
#endif
#ifdef HES_INTERACTIVE_CPU
            if(activity.active(mach_absolute_time()) || lightActivity.active(mach_absolute_time()))kick();
#endif
            if(__atomic_load_n(&canoeIO.submittedCommands,__ATOMIC_ACQUIRE)!=ops)kick();
            return;
        }
        scheduleSample();
    }
    static void run(thread_call_param_t p,thread_call_param_t){
        static_cast<HesPerfWorker *>(p)->sample();
    }
    void start(){
        task=thread_call_allocate_with_options(run,this,THREAD_CALL_PRIORITY_KERNEL,THREAD_CALL_OPTIONS_ONCE);
        if(!task){perf.fail(13);report(0,-1000);}
#ifdef HES_INTERACTIVE_CPU
        else __atomic_store_n(&ready,1u,__ATOMIC_RELEASE);
#endif
    }
#ifdef HES_MOTION_GPU
    uint64_t motionOffer=0;
    unsigned motionTakes=0,tailHigh=0;
#endif
};
static HesPerfWorker hesPerf{};
#ifdef HES_MOTION_GPU
// Only called on an admitted WindowServer submission with an empty GPU
// queue and g.lock held. This path cannot create or extend a boost.
extern "C" unsigned hes_gpu_take_motion(){
    if(!__atomic_load_n(&hesPerf.motionOffer,__ATOMIC_ACQUIRE))return 0;
    const auto offer=__atomic_exchange_n(&hesPerf.motionOffer,0ull,__ATOMIC_ACQ_REL);
    const unsigned target=unsigned(offer&7u);
    const auto sample=offer>>3;
    const auto now=mach_absolute_time();
    const auto status=hes_panel_gpu();
    if(!sample || sample>now || HesPerfWorker::millis(now-sample)>=hesufs::CanoeGovernor::sampleMs ||
       !HesPerfWorker::offerEligible(target,status) || __atomic_load_n(&storageFail,__ATOMIC_ACQUIRE) ||
#ifdef HES_BLANK_PACE
       __atomic_load_n(&hes_panel_blanked,__ATOMIC_ACQUIRE) ||
#endif
       __atomic_load_n(&hes_panel_dark,__ATOMIC_ACQUIRE))return 0;
    if(target!=6 && target!=7){
        const auto input=__atomic_load_n(&hesPerf.lastInput.until,__ATOMIC_ACQUIRE);
        if(!input || input>now ||
           HesPerfWorker::millis(now-input)>=hesufs::Interaction::duration(true,0))return 0;
        __atomic_fetch_add(&hesPerf.uiTakes,1u,__ATOMIC_RELAXED);
    }else __atomic_fetch_add(&hesPerf.motionTakes,1u,__ATOMIC_RELAXED);
    return target;
}
#endif
#if defined(HES_BALDUR_DESKTOP) && !defined(HES_BALDUR_DVFS)
#ifdef HES_IDLE_POWER
extern "C" void hes_display_quiet(bool quiet){hesPerf.panel(quiet);}
#else
extern "C" void hes_display_quiet(bool quiet){hesPerf.changed(quiet);}
#endif
#endif
#if defined(HES_BALDUR_DVFS) || defined(HES_UI_MEMLAT)
namespace hesmem { namespace { static HesPerfWorker::Window tx{},ram{}; } }
#include HES_BALDUR_MEMLAT_SOURCE
#include "baldur_memlat.inc"
#endif
#ifdef HES_BALDUR_DVFS
// BaldurA840Core gpu_gap_reason uses serialized doorbells, not the time
// a client first tried to acquire the lock or a later sampler timestamp.
extern "C" void hes_gpu_posted(){
    using namespace hesufs::baldur;
    static uint64_t previous;
    const auto now=mach_absolute_time();
    const auto gap=previous && now>previous?HesPerfWorker::nanoTime(now-previous):0;
    previous=now;
    const unsigned kick=gap>=DCVS_RESUME_NS?GPU_KICK_RESUME:
                        gap>=DCVS_WAKE_NS?GPU_KICK_FOLLOW:0u;
    __atomic_add_fetch(&hesPerf.issuedJobs,1ull,__ATOMIC_RELEASE);
    if(kick)__atomic_fetch_or(&hesPerf.gapKicks,kick,__ATOMIC_RELEASE);
    if(__atomic_load_n(&hesPerf.ready,__ATOMIC_ACQUIRE))hesPerf.kick(1);
}
extern "C" void hes_fp16_begin(){
    if(!__atomic_load_n(&hesPerf.ready,__ATOMIC_ACQUIRE) ||
       __atomic_load_n(&hes_panel_dark,__ATOMIC_ACQUIRE))return;
    uint64_t end=0;
    clock_interval_to_deadline(96,1000000,&end);
    hesPerf.copyActivity.extend(end);
    hesPerf.kick(1);
}
#endif
#if defined(HES_BALDUR_DVFS) || defined(HES_BALDUR_DESKTOP)
// The completion path still owns the submit lock. Queue one early sample
// only for a deferred vote. Re-evaluate the target and thermal limits on
// the original worker after the lock is released. No HFI wait here.
extern "C" void hes_gpu_retired(){
#ifdef HES_BALDUR_DVFS
    __atomic_add_fetch(&hesPerf.retiredJobs,1ull,__ATOMIC_RELEASE);
#else
    const auto ack=hes_panel_gpu();
    const unsigned level=ack>>16 ? 0u : ack&255u;
#ifdef HES_FRAME_BW
    if(ack==0x507 || ack==0x70b)
        __atomic_fetch_add(hesPerf.ddrJobs+(level==11),1u,__ATOMIC_RELAXED);
#ifdef HES_MOTION_GPU
    if(ack==0x90e)__atomic_fetch_add(&hesPerf.motionJobs,1u,__ATOMIC_RELAXED);
    if(ack==0x90d)__atomic_fetch_add(&hesPerf.stepJobs,1u,__ATOMIC_RELAXED);
#endif
#endif
#ifdef HES_C4
    if(hesPerf.steady())__atomic_store_n(&hesPerf.idleAfterRetire,1u,__ATOMIC_RELEASE);
#endif
    if(hesPerf.quiet())hesPerf.changed(false);
    const unsigned bin=level==3 ? 0u : level==7 ? 1u : level==11 ? 2u : 3u;
    __atomic_fetch_add(hes_retire_votes+bin,1u,__ATOMIC_RELAXED);
#endif
    if(!__atomic_load_n(&hesPerf.retryAtRetire,__ATOMIC_ACQUIRE) ||
       !__atomic_exchange_n(&hesPerf.retryAtRetire,0u,__ATOMIC_ACQ_REL))return;
#ifndef HES_BALDUR_DVFS
    __atomic_fetch_add(hes_retire_votes+4,1u,__ATOMIC_RELAXED);
#endif
    uint64_t at=0;
    clock_interval_to_deadline(25,1000,&at);
    thread_call_enter_delayed(hesPerf.task,at);
}
#endif
#ifdef HES_PANEL_WAKE
extern "C" void hes_gpu_panel_wake(bool visible){
    uint64_t end=0;
#ifdef HES_UI_MEMLAT
    __atomic_store_n(&hesPerf.tapDown,0ull,__ATOMIC_RELEASE);
    __atomic_store_n(&hesPerf.tapUp,0ull,__ATOMIC_RELEASE);
#endif
#ifdef HES_MOTION_GPU
    __atomic_store_n(&hesPerf.motionOffer,0ull,__ATOMIC_RELEASE);
#endif
#ifdef HES_FRAME_BW
    // Invalidate stale work on both edges. Only real input and latches
    // may extend the GPU vote, even after a successful wake.
    (void)visible;
#else
    if(visible)clock_interval_to_deadline(1600,1000000,&end);
#endif
#ifdef HES_FRAME_VOTE
    __atomic_store_n(&hes_gpu_frame_stamp,0ull,__ATOMIC_RELEASE);
#ifdef HES_SYNC_PAIR
    __atomic_store_n(&hes_sync_pair_sample,0ull,__ATOMIC_RELEASE);
#endif
#endif
    const auto old=__atomic_exchange_n(&hesPerf.panelWake.until,end,__ATOMIC_ACQ_REL);
    if((old || end) && __atomic_load_n(&hesPerf.ready,__ATOMIC_ACQUIRE))hesPerf.kick(1);
}
#endif
#ifdef HES_BALANCED_DVFS
extern "C" void hesObserveReadClass(){hesPerf.observeRead();}
#endif
#ifdef HES_PANEL
extern "C" void hes_prime_stats(unsigned *v){
    for(unsigned i=0;i<2;i++)v[i]=__atomic_load_n(hesPerf.prime+i,__ATOMIC_ACQUIRE);
    v[2]=__atomic_load_n(&canoeIO.repeatReads,__ATOMIC_RELAXED);
    v[3]=__atomic_load_n(&canoeIO.readPages,__ATOMIC_RELAXED);
}
extern "C" void hes_panel_cpu(unsigned *out){
    auto then=__atomic_load_n(&hesPerf.lastSample,__ATOMIC_ACQUIRE);
    for(unsigned i=0;i<7;i++)out[i]=__atomic_load_n(hesPerf.stats+i,__ATOMIC_ACQUIRE);
    out[7]=__atomic_load_n(&canoeIO.submittedCommands,__ATOMIC_RELAXED);
    uint64_t ns=0;
    absolutetime_to_nanoseconds(mach_absolute_time()-then,&ns);
    out[8]=then?unsigned(ns/1000000):~0u;
    // Separate baselines. Never mutate the governor's 100 ms window.
    static unsigned busy[8],total[8],valid;
    unsigned sum[2]={},ticks[2]={};
    for(unsigned i=0;i<8;i++){
        auto p=__atomic_load_n(&hes_processors[i],__ATOMIC_ACQUIRE);
        if(!p){valid&=~(1u<<i);continue;}
        unsigned t[4]={};hes_cpu_ticks(p,t);
        unsigned b=t[0]+t[1]+t[3],n=b+t[2],db=b-busy[i],dt=n-total[i];
        if((valid&(1u<<i)) && dt && dt<=10000 && db<=dt){
            sum[i>=6]+=db;ticks[i>=6]+=dt;
        }
        busy[i]=b;total[i]=n;valid|=1u<<i;
    }
    for(unsigned d=0;d<2;d++)out[9+d]=ticks[d]?100*sum[d]/ticks[d]:999;
}
#endif
}
#ifdef HES_INTERACTIVE_CPU
// HWSCHED keeps DCVS off. Use successful WindowServer submissions
// as a burst signal, not as measured GPU utilization.
static void hes_submit_burst(uint64_t &previousSubmit,bool display=false){
    const auto now=mach_absolute_time();
    auto prev=__atomic_load_n(&previousSubmit,__ATOMIC_RELAXED);
    if(now<=prev || !__atomic_compare_exchange_n(&previousSubmit,&prev,now,false,
        __ATOMIC_RELAXED,__ATOMIC_RELAXED))return;
    uint64_t ns=0;
    if(prev)absolutetime_to_nanoseconds(now-prev,&ns);
    const bool pair=prev && ns<=45000000ULL;
    bool isolated=false;
#ifdef HES_WS_OVERLAP
    if(display){
        // R177i: two passes in one otherwise quiet display update get a
        // short vote. A third pass or a new latch gets the full window.
        // Concurrent input or client work can only extend the deadline.
        static unsigned lastLatch;
        static uint64_t lastPair;
        const auto latch=__atomic_load_n(hes_dpu_counts+4,__ATOMIC_ACQUIRE);
        const auto old=__atomic_exchange_n(&lastLatch,latch,__ATOMIC_RELAXED);
        if(pair){
            const auto prior=__atomic_exchange_n(&lastPair,now,__ATOMIC_RELAXED);
            isolated=old==latch && prior!=prev && !hesPerf.activity.active(now) &&
                !hesPerf.lightActivity.active(now);
        }
    }
#else
    (void)display;
#endif
    if(pair)hesPerf.hint(false,35,isolated);
}
extern "C" void hes_ws_cpu_hint(){
    static uint64_t previousSubmit;
#ifdef HES_EDGE_INPUT
    hesPerf.submitted(true);
#endif
#ifdef HES_ICELAND_DVFS
    __atomic_store_n(&hesPerf.wsReady,1u,__ATOMIC_RELEASE);
#endif
    hes_submit_burst(previousSubmit,true);
}
#ifdef HES_ICELAND_DVFS
extern "C" void hes_client_cpu_hint(){
    static uint64_t previousClient;
#ifdef HES_EDGE_INPUT
    hesPerf.submitted(false);
#endif
#ifdef HES_WS_OVERLAP
    // Count the work, but don't prime or renew the foreground burst timer.
    if(hesBackgroundSubmit())return;
#endif
    hes_submit_burst(previousClient);
}
#endif
extern "C" void hes_cpu_hint(bool touch,unsigned gpu){hesPerf.hint(touch,gpu);}
#ifdef HES_UI_MEMLAT
extern "C" void hes_cpu_touch_phase(unsigned was,unsigned down){hesPerf.touchPhase(was,down);}
extern "C" uint64_t hes_cpu_click_tick(){
    return __atomic_load_n(&hesPerf.tapUp,__ATOMIC_ACQUIRE);
}
#ifdef HES_DAILY_ROUTES
extern "C" uint64_t hes_click_system(uint64_t up,unsigned *v,uint64_t *stats){
    if(!up || up!=hes_cpu_click_tick())return 0;
    for(unsigned i=0;i<3;i++)v[i]=__atomic_load_n(hesPerf.tapBase+i,__ATOMIC_RELAXED);
    if(stats)for(unsigned i=0;i<3;i++)stats[i]=__atomic_load_n(hesPerf.tapStats+i,__ATOMIC_RELAXED);
    v[3]=__atomic_load_n(&canoeIO.submittedCommands,__ATOMIC_RELAXED);
    v[4]=__atomic_load_n(&storageReads,__ATOMIC_RELAXED);
    const auto snap=__atomic_load_n(&hesPerf.tapPolicy,__ATOMIC_ACQUIRE);
    __atomic_thread_fence(__ATOMIC_ACQUIRE);
    return up==hes_cpu_click_tick()?snap:0;
}
#endif
#endif
#endif
#ifdef HES_IDLE_POWER
#define HES_PDP_READ_ACTIVITY() hesPerf.diskKick()
#else
#define HES_PDP_READ_ACTIVITY() hesPerf.kick()
#endif
