#pragma once
#include <stdint.h>
namespace hesufs {
// TSENS peak in 0.01 C. The daily profile starts cooling at 65 C, warms at
// 74 C and withdraws its vote at 80 C. HES_PERF adopts the wider
// hardware-safe band of the same-SoC UniXNU-baldur governor (tier1 110 C,
// critical <125 C) while keeping an earlier 110 C hard stop.
#ifdef HES_PERF
static constexpr int HES_THERM_COOL=880, HES_THERM_WARM=980, HES_THERM_HOT=1100;
#else
static constexpr int HES_THERM_COOL=650, HES_THERM_WARM=740, HES_THERM_HOT=800;
#endif
// One AP owner of PDP TX channel 0. Never recycle an unanswered transaction.
// Touch and GPU callbacks only extend deadlines. The storage worker remains
// the sole SCMI writer. A shorter hint cannot truncate a concurrent one.
struct Interaction {
    uint64_t until=0;
    static unsigned duration(bool touch,unsigned gpu){
        return touch?260u:(gpu>100?0u:gpu>=55?220u:gpu>=25?180u:0u);
    }
    void extend(uint64_t deadline){
        auto old=__atomic_load_n(&until,__ATOMIC_RELAXED);
        while(old<deadline && !__atomic_compare_exchange_n(&until,&old,deadline,
              false,__ATOMIC_RELEASE,__ATOMIC_RELAXED)){}
    }
    bool active(uint64_t now)const{return now<__atomic_load_n(&until,__ATOMIC_ACQUIRE);}
};
// One sample per 100 ms during a bounded activity window. Use the
// busiest logical CPU so a serial UI task is not diluted by seven idle CPUs.
struct CpuDemand {
    struct Sample {unsigned busy,idle;};
    Sample previous[8]{};
    unsigned valid=0,peak=0,clusters=0;
    bool raised=false;
    void clear(){valid=peak=clusters=0;raised=false;}
    template<class Read> bool sample(Read read){
        peak=0;
        unsigned busiest[2]={};
        for(unsigned i=0;i<8;i++){
            unsigned bit=1u<<i;
            Sample cur{};
            if(!read(i,cur)){valid&=~bit;continue;}
            auto old=previous[i];previous[i]=cur;
            if(!(valid&bit)){valid|=bit;continue;}
            // Unsigned differences include a single 32-bit counter wrap.
            unsigned b=cur.busy-old.busy, idle=cur.idle-old.idle;
            if(b>20 || idle>20 || b+idle<6 || b+idle>20)continue;
            unsigned pct=b*100/(b+idle);
            if(pct>peak)peak=pct;
            unsigned d=i<6?0:1;
            if(pct>busiest[d])busiest[d]=pct;
        }
        // Iceland's high-utilization thresholds, with separate release bands.
        for(unsigned d=0;d<2;d++){
            unsigned bit=1u<<d;
            unsigned high=d?70:55;
            if(busiest[d]>=((clusters&bit)?high-20:high))clusters|=bit;
            else clusters&=~bit;
        }
        raised=peak>=(raised?45u:75u);
        return raised;
    }
};
#ifdef HES_BALANCED_DVFS
#ifdef HES_UI_MEMLAT
// A merged READ(10) can move 256 pages for one doorbell. Count real
// 4 KiB reads over consecutive worker samples, not callbacks or hits.
// No new timer, no use of the benchmark entry point and no synthetic UI.
struct ForegroundReads {
    uint64_t start=0,last=0,until=0,run=0,rest=0;
    unsigned baseline=0,windows=0;
    bool sample(uint64_t ms,unsigned pages,uint64_t input,uint64_t exec,
                int peak,bool enabled,bool warm){
        const bool touched=input && input<=ms && ms-input<6000;
        const bool launched=exec && exec<=ms && ms-exec<6000;
        if(!enabled || warm || peak<0 || peak>=HES_THERM_COOL+50 || (!touched && !launched) ||
           ms<last || !ms){
            *this={};return false;
        }
        if(!last || ms-last>25 || ms<rest){
            start=last=ms;baseline=pages;windows=0;until=run=0;
            return false;
        }
        last=ms;
        if(run && ms-run>=1200){
            rest=ms+400;run=until=0;windows=0;baseline=pages;start=ms;
            return false;
        }
        const auto dt=ms-start;
        if(dt>=4){
            const unsigned n=pages-baseline;
            baseline=pages;start=ms;
            // Accept one wrap. Reject impossible jumps and an old snapshot.
            if(dt>25 || n>dt*4096){
                until=run=0;windows=0;
                return false;
            }
            // Require two windows at >=128 MiB/s, or at least 2 MiB at
            // >=256 MiB/s in a single sample. Keep short inter-command gaps.
            if(n>=dt*33){
                if(windows<2)++windows;
                if(windows>=2 || (n>=512 && n>=dt*66)){
                    if(!run)run=ms;
                    until=ms+48;
                }
            }else windows=0;
        }
        if(ms>=until)run=0;
        return ms<until;
    }
    // Existing foreground floors only. Avoid peak CPU clocks in the
    // cooling band, never override a firmware ceiling.
    static unsigned floor(unsigned d,bool cooling){
        return cooling ? (d?2496000u:2112000u) : (d?2668800u:2496000u);
    }
};
#endif

// Only lower a previously computed floor. Firmware and the existing hot
// latch retain precedence even for an interactive submitter.
struct DesktopBudget {
    enum Band : unsigned { Interactive, RecentUI, Background, Cooling, Compute };
    bool desktop=false,cooling=false;
    uint64_t lastMs=0,coolStart=0,computeStart=0;
#ifdef HES_PERF
    bool computing=false;
#endif
    // XNU osfmk/kern/kern_types.h perfcontrol_class_t. No guesses about
    // kernel workers, promoted threads or unknown classes.
    static bool uiClass(unsigned cls){return cls==7 || cls==9;}
    // An input timestamp, never the sampling time, starts this window.
    // It cannot be extended by a redraw, storage I/O or busy CPU.
    uint64_t edgeUntil(uint64_t now,uint64_t touch,uint64_t duration,int peak,
                       bool allowed,bool boot,bool dark)const{
        if(!desktop || boot || !allowed || dark || cooling || peak<0 || peak>=HES_THERM_COOL ||
           !touch || touch>now || now-touch>=duration || touch>UINT64_MAX-duration)return 0;
        return touch+duration;
    }
    Band sample(uint64_t nowMs,int peak,bool dock,bool boot,bool launch,
                uint64_t inputMs,uint64_t uiMs
#ifdef HES_PERF
                ,bool sustained=false
#endif
                ){
        desktop=desktop || dock;
        if(boot || !desktop)return Interactive;
        if(nowMs<lastMs || nowMs-lastMs>25)coolStart=0;
        lastMs=nowMs;
        if(peak<0 || peak>=HES_THERM_COOL){
            cooling=true;
#ifdef HES_PERF
            computing=false;computeStart=0;
#endif
        }
        if(!cooling || peak<0 || peak>HES_THERM_COOL-50)coolStart=0;
        else if(!coolStart)coolStart=nowMs;
        else if(nowMs-coolStart>=1000){cooling=false;coolStart=0;}
        const bool input=inputMs && inputMs<=nowMs;
        if(launch || (input && nowMs-inputMs<Interaction::duration(true,0)))return Interactive;
#ifdef HES_PERF
        // Sustained compute: after 400 ms of continuous CPU demand release
        // the 2.0/2.2 GHz background cap. Cooling, sensor loss and input
        // still take precedence; an idle desktop returns to Background.
        if(sustained && !cooling && peak>=0 && peak<HES_THERM_COOL){
            if(!computeStart)computeStart=nowMs;
            if(nowMs>=computeStart && nowMs-computeStart>=400){
                computing=true;
                return Compute;
            }
        }else{computing=false;computeStart=0;}
#endif
        // A read cannot start a boost on its own or extend the input window.
        if(input && nowMs-inputMs<4000 && uiMs>=inputMs && uiMs<=nowMs &&
           nowMs-uiMs<250)return RecentUI;
        return cooling?Cooling:Background;
    }
    static unsigned clamp(Band band,unsigned domain,unsigned requested){
        if(band==Interactive)return requested;
        if(band==Cooling)return 0;
#ifdef HES_PERF
        if(band==Compute)return requested;
#endif
        unsigned cap=band==RecentUI?(domain?2668800u:2496000u):(domain?2200000u:2000000u);
        return requested<cap?requested:cap;
    }
    // With EDGE the compositor prefers Prime. An input by itself should
    // not request near-peak clocks on all six other cores. A measured CPU
    // burst, a UFS boost, startup and an actual foreground exec take priority.
    unsigned edgeFloor(Band band,unsigned domain,unsigned requested,bool busy,
                       bool boot,bool launch,bool quiet)const{
        const auto floor=clamp(band,domain,requested);
        if(boot || !desktop || launch || busy)return floor;
        if(quiet && band==Background)return 0;
#ifdef HES_PERF
        if(band==Compute)return floor;
#endif
        if(!domain && band==Interactive && floor>2200000u)return 2200000u;
        return floor;
    }
};
#endif
#ifdef HES_BALDUR_DVFS
// SPDX-License-Identifier: BSD-2-Clause-Patent
// UniXNU-baldur d8b36024, package/BaldurA840/BaldurA840Core.c.
// Same gpu_ui_floor_ex state machine. Supply power state from the caller.
// Keep constants local to avoid changing the surrounding XNU macros.
namespace baldur {
enum : uint32_t { GPU_KICK_RESUME=1u, GPU_KICK_TOUCH=2u, GPU_KICK_FOLLOW=4u,
                  GPU_KICK_DISPLAY=32u, GPU_KICK_PANEL_WAKE=64u };
constexpr uint64_t DCVS_WAKE_NS=32000000, DCVS_RESUME_NS=50000000,
                   DCVS_UI_GAP_NS=45000000, DCVS_UI_HOLD_NS=160000000,
                   DCVS_BATT_QUIET_NS=64000000, DCVS_DISP_HOLD_NS=250000000;
constexpr uint32_t DCVS_ACTIVE_MS=8, DCVS_WAKE_HZ=826000000, DCVS_UI_HZ=902000000,
                   DCVS_UI_COOL_HZ=1000000000, DCVS_AC_DISP_HZ=646000000,
                   DCVS_AC_IDLE_HZ=578000000;
static constexpr unsigned min32(unsigned a,unsigned b){return a<b?a:b;}
struct gpu_ui_window {
    uint64_t last_submit, ui_until, wake_until, peak_until, display_until, panel_until;
    uint32_t streak;
};

static inline uint32_t
gpu_ui_floor_ex(struct gpu_ui_window *ui, uint64_t now, uint32_t kicks, uint32_t submitted,
    uint32_t depth, uint64_t head_ns, bool heavy, uint32_t ui_hz, uint32_t peak_hz, bool battery)
{
    if (submitted) {
        /* Servicing isolated 32-45 ms updates promptly must not turn
         * three of them into a perpetual UI and DDR boost. A real burst,
         * touch, backlog or heavy work still gets the normal response. */
        const bool sparse = (kicks & GPU_KICK_FOLLOW) && submitted <= 2u && depth <= 1u && !heavy;
        const bool repeat = ui->last_submit && now - ui->last_submit <= DCVS_UI_GAP_NS &&
            !(kicks & GPU_KICK_RESUME) && !sparse;
        if (!repeat) ui->streak = 0;
        ui->streak = min32(ui->streak + min32(submitted, 3u), 3u);
        /* One retired desktop update can straddle two samples (1 + 1). */
        const bool light_start = battery && !depth && !heavy &&
            now >= ui->ui_until && now >= ui->peak_until &&
            now - ui->last_submit < 2ull * DCVS_ACTIVE_MS * 1000000ull;
        if (repeat && ui->streak >= (light_start ? 3u : 2u))
            ui->ui_until = now + DCVS_UI_HOLD_NS;
        ui->last_submit = now;
        ui->wake_until = now + DCVS_WAKE_NS;
    }
    if (kicks & (GPU_KICK_TOUCH | GPU_KICK_DISPLAY)) {
        ui->ui_until = now + DCVS_UI_HOLD_NS;
        ui->display_until = now + DCVS_DISP_HOLD_NS;
    }
    /* A panel transition spans the first full compositor sampling window.
     * Ordinary display updates must never extend this one-shot floor. */
    if (kicks & GPU_KICK_PANEL_WAKE) ui->panel_until = now + 1600ull * 1000000ull;
    /* Watch the same outstanding fence, not a new single fence in each
     * sample. Keep a short peak for a backlog or a missed frame budget. */
    const bool backlog = depth > ((kicks & GPU_KICK_RESUME) ? 2u : 1u);
    if (heavy || backlog || head_ns >= 5500ull * 1000ull)
        ui->peak_until = now + DCVS_WAKE_NS;
    if (now < ui->peak_until) return peak_hz;
    /* Expire UI/DDR votes on Battery after 64 ms without a submit or touch. */
    if (battery && !depth && now < ui->ui_until && now - ui->last_submit >= DCVS_BATT_QUIET_NS &&
        ui->ui_until - now <= DCVS_UI_HOLD_NS - DCVS_BATT_QUIET_NS)
        ui->ui_until = 0;
    if (now < ui->ui_until || now < ui->panel_until) return ui_hz;
    if (now < ui->wake_until) return DCVS_WAKE_HZ;
    /* R165: On AC/bypass while panel is awake, avoid 222 MHz / BW1 cold-frame
     * rotation stalls (11.6 ms) by keeping a cool 578/646 MHz interactive floor. */
    if (!battery) {
        return (now < ui->display_until) ? DCVS_AC_DISP_HZ : DCVS_AC_IDLE_HZ;
    }
    return 0;
}

} // namespace baldur
#endif
#if defined(HES_BALDUR_DVFS) || defined(HES_MOTION_GPU)
namespace baldur {
#ifndef HES_BALDUR_DVFS
constexpr uint32_t DCVS_ACTIVE_MS=8;
#endif
// A840 XO0 counts active time at 19.2 MHz. R176e accumulates independent
// windows for short GPU peaks and the MEMLAT request. Discard the baseline
// on a failed read, clock reset or a gap in the performance worker.
struct GpuLoad {
    uint64_t stamp=0,ticks=0,run=0,mlNs=0,mlBusy=0;
    bool heavy=false,load=false;
    void sample(uint64_t now,uint64_t counter){
        const uint64_t ns=now-stamp,delta=counter-ticks;
        const bool valid=stamp && ticks && counter && ns && ns<=100000000 &&
                         delta<=1920000 && counter>=ticks;
        stamp=now;ticks=counter;
        heavy=load=false;
        if(!valid){run=mlNs=mlBusy=0;return;}
        const uint64_t raw=delta*625/12;
        const uint64_t busy=raw<ns?raw:ns;
        const uint64_t span=ns<1000000?1000000:ns;
        run=busy*100>=span*45?run+ns:0;
        heavy=busy*100>=span*60 || run>=16000000;
        mlNs+=ns;mlBusy+=busy;
        if(mlNs>=DCVS_ACTIVE_MS*1000000ull){
            load=mlBusy*20>mlNs*7;
            mlNs=mlBusy=0;
        }
    }
};

} // namespace baldur
#endif
#ifdef HES_MOTION_GPU
// Keep the balanced governor. Use Baldur's 32 ms hold and A840 busy
// thresholds only on confirmed moving frames after physical input.
// A timer gap, XO0 reset or invalid reading revokes an existing hold.
struct MotionGpu {
    baldur::GpuLoad busy{};
    uint64_t until=0;
#ifdef HES_UI_MEMLAT
    bool continuous=false;
#endif
    bool active(uint64_t now,uint64_t counter,bool timed=false){
        if(!counter || now<=busy.stamp || now-busy.stamp>25000000ull ||
           counter<busy.ticks || counter-busy.ticks>1920000ull){
            busy={};until=0;
        }
#ifdef HES_UI_MEMLAT
        continuous=busy.stamp && busy.ticks;
#endif
        busy.sample(now,counter);
        // Independent 8+ ms XO0 window, above 35% active time. A cost
        // sample alone never starts the peak or survives a counter reset.
        if(busy.heavy || (timed && busy.load))until=now+32000000ull;
        return now<until;
    }
};
#endif
#ifdef HES_BALDUR_DVFS
namespace baldur {
// Match the same unfinished HWSCHED job on successive samples. A counter
// wrap or a different head cannot inherit the previous job's age.
struct DesktopGpu {
    gpu_ui_window ui{};
    GpuLoad busy{};
    uint64_t input=0,panel=0,head=0,headStart=0;
    unsigned last=0;
    bool started=false;
    unsigned update(uint64_t now,uint64_t press,uint64_t wake,unsigned kicks,
                    uint64_t issued,uint64_t done,bool enabled,bool cool,uint64_t counter){
        const unsigned count=started?unsigned(issued)-last:0;
        last=unsigned(issued);
        started=true;
        if(press && input!=press && press<=now && now-press<DCVS_UI_HOLD_NS)
            kicks|=GPU_KICK_TOUCH;
        input=press;
        if(wake && wake>now && panel!=wake)kicks|=GPU_KICK_PANEL_WAKE|GPU_KICK_DISPLAY;
        panel=wake;
        if(!enabled || now<ui.last_submit || now<headStart){
            ui={};busy={};head=headStart=0;
            return 0;
        }
        if(issued && issued-done==1){
            if(issued!=head){head=issued;headStart=now;}
        }else head=headStart=0;
        // A failed retire is never a reason to keep increasing clocks.
        if(head && now-headStart>=500000000ull){ui={};busy={};return 0;}
        busy.sample(now,counter);
        // No verified AC indication on this port. Use Baldur's battery
        // timeout. Only a real counter delta can signal GPU utilization.
        const unsigned hz=gpu_ui_floor_ex(&ui,now,kicks,count,head?1u:0u,
            head?now-headStart:0,busy.heavy,cool?DCVS_UI_COOL_HZ:DCVS_UI_HZ,
            cool?DCVS_UI_COOL_HZ:DCVS_UI_HZ,true);
        return hz>=DCVS_UI_COOL_HZ?5u:hz>=DCVS_UI_HZ?4u:hz>=DCVS_WAKE_HZ?3u:0u;
    }
};

} // namespace baldur
#endif
#if defined(HES_BALDUR_DVFS) || defined(HES_FRAME_BW)
namespace baldur {
// The .117 DT maps gpuss-0..10 and DDR to TSENS5 channels 0..11. Match
// Baldur's three full scans. A missing channel invalidates this sample.
struct GpuTemperature {
    uint64_t previous=0;
    unsigned complete=0;
    bool limited=false;
    int read(const volatile unsigned *tm,uint64_t now){
        if(!tm || !previous || now<previous || now-previous>500000000ull)complete=0;
        previous=now;
        if(!tm)return -1;
        int peak=0;
        for(unsigned i=0;i<12;i++){
            const unsigned raw=tm[0xa0/4+i];
            const int value=int((raw&4095)^2048)-2048;
            if(raw==~0u || !(raw&(1u<<21)) || value<=0 || value>=1500){
                complete=0;
                return -1;
            }
            if(value>peak)peak=value;
        }
        if(complete<3)++complete;
        if(peak>=740)limited=true;
        else if(peak<=700)limited=false;
        return complete==3 && !limited?peak:-1;
    }
};

} // namespace baldur
#endif
#ifdef HES_FRAME_BW
// A new UI vote never starts from the timer or a storage interrupt.
// Require recent input and two actual latches within the motion window.
struct FrameBandwidth {
    unsigned frame=0;
    uint64_t lastMs=0;
    bool moving=false;
#ifdef HES_MOTION_GPU
#ifdef HES_UI_MEMLAT
    // Follow Baldur's 32 ms wake interval on an isolated contact. Use
    // the original HID timestamp. Repeated reports, latches and unrelated
    // submissions cannot perpetually refresh the early bandwidth window.
    uint64_t priorInput=0,firstInput=0;
    bool firstFrame(uint64_t ms,uint64_t input,bool allow){
        if(!input || input>ms || input<priorInput){
            priorInput=input<=ms?input:0;firstInput=0;return false;
        }
        if(!priorInput || input-priorInput>=160)firstInput=input;
        priorInput=input;
        if(!allow || !firstInput || ms-firstInput>=32){
            firstInput=0;return false;
        }
        return true;
    }
    // CPU restraint must not depend on eligibility for a faster GPU.
    // requested() forgets its pair at 74 C. Keep a separate, passive
    // pair here so a hot scroll cannot undo its own CPU restraint.
    struct Compositor {
        uint64_t seen=0,edge=0;
        unsigned frame=0;
        bool pair=false;
        bool bound(uint64_t ms,uint64_t input,uint64_t cost,unsigned latched,bool eligible){
            if(!eligible || !input || ms<input || ms-input>=Interaction::duration(true,0)){
                *this={};return false;
            }
            if(!seen || ms<seen || ms-seen>25 || latched<frame){
                edge=0;pair=false;
            }else if(latched>frame){
                pair=edge && ms-edge<=45;edge=ms;
            }else if(ms-edge>45)pair=false;
            seen=ms;frame=latched;
            // cost is published only after two expensive completed
            // WindowServer jobs in three. HID packets may be more recent.
            return pair && cost && cost<=ms && ms-cost<45;
        }
        static unsigned trim(unsigned domain,unsigned requested){
            const unsigned limit=domain?2112000u:1996800u;
            return requested<limit?requested:limit;
        }
        // A previous expensive frame is not evidence that the GPU is
        // still busy during a long wait for the next CA update. Preserve
        // the ordinary Prime scroll floor for the remainder of that gap.
        // This cannot raise an OPP above scrollFloor or the warm/hot cap.
        static bool trimPrime(uint64_t ms,uint64_t release,uint64_t cost){
            return !release || release>ms || ms-release>=180 ||
                   (cost>=release && cost<=ms && ms-cost<12);
        }
    } compositor{};
#endif
    // Baldur DCVS_UI_GAP_NS. The longer DDR window alone is not evidence
    // of a scrolling UI. Record the actual gap between two observations.
    bool scrollPair=false;
    bool scrolling(uint64_t ms)const{
        return moving && scrollPair && ms>=lastMs && ms-lastMs<=45;
    }
    // Use the previous worker sample. A single busy task can set the
    // cluster bit for all six cores. During a confirmed scroll let the
    // Prime pair keep the compositor responsive, and trim its extra
    // boost only while the existing 65/60 C cooling latch is set.
    unsigned scrollFloor(unsigned domain,unsigned floor,uint64_t ms,uint64_t inputMs,
                         bool cooling,bool reserved)const{
        if(reserved || !moving || !lastMs || ms<lastMs || ms-lastMs>55 ||
           !inputMs || ms<inputMs || ms-inputMs>=Interaction::duration(true,0))return floor;
        if(domain && !cooling)return floor;
        const unsigned cap=domain?2668800u:2200000u;
        return floor<cap?floor:cap;
    }
#endif
    bool requested(unsigned level,uint64_t ms,uint64_t inputMs,unsigned latched,
                   int peak,bool desktop,bool boot,bool dark,bool pressure){
        // Scroll deceleration can outlast the 260 ms touch hint. Permit
        // two extra touch windows only while the compositor remains late.
        const unsigned recent=pressure?780u:260u;
        if(!desktop || boot || dark || (level!=1 && level!=2) ||
           peak<0 || peak>=HES_THERM_WARM || !inputMs || inputMs>ms || ms-inputMs>=recent){
            frame=latched;lastMs=0;moving=false;return false;
        }
        if(lastMs && (ms<lastMs || ms-lastMs>55)){lastMs=0;moving=false;}
        if(frame!=latched){
            moving=lastMs && latched>frame;
#ifdef HES_MOTION_GPU
            scrollPair=moving && ms-lastMs<=45;
#endif
            lastMs=ms;frame=latched;
        }
        return moving;
    }
};
#endif
struct CanoeGovernor {
    bool boosted=false,hot=false;
    // Stock-117 ufs-qcom counts doorbells per 5 ms. A single boot read
    // must not hold the CPU domains at their maximum while waiting for Dock.
    static constexpr unsigned sampleMs=5, rearmMs=1000;
    // Use Iceland's CPU hot/cool bands. HES only withdraws its own vote.
    static bool inhibit(int peak){return peak<0 || peak>=HES_THERM_HOT;}
    unsigned select(unsigned commands,int peak,bool fault,bool rearm,bool interactive=false,bool light=false){
        if(inhibit(peak))hot=true;
        else if(peak<=720 && rearm)hot=false;
        if(fault || hot){boosted=false;return 0;}
        if(commands>128)boosted=true;
        else if(commands<64)boosted=false;
        return boosted || interactive ? 1u : light ? 3u : 0u;
    }
    static unsigned khz(unsigned mode,unsigned domain){
        return mode==1?(domain?2668800u:2496000u):0;
    }
#ifdef HES_ICELAND_DVFS
    // Iceland's percentages, applied to frequencies, never to SCMI indices.
    // The actual OPP is also constrained by PERF_LIMITS_GET at each change.
    static unsigned floor(unsigned domain,unsigned cap,bool boot,bool busy,
                          bool touch,bool heavy,bool light,bool warm
#ifdef HES_PERF
                          ,bool sustained=false
#endif
                          ){
#ifdef HES_PERF
        if(sustained){
            // Same-SoC Baldur AC release: both clusters up to the live
            // firmware cap (3.6288 / 4.3968 GHz), still subject to the
            // thermal veto and live PERF_LIMITS_GET bounds in update().
            const unsigned pct=domain?98u:96u;
            const unsigned want=unsigned(uint64_t(cap)*pct/100u);
            const unsigned limit=warm?khz(1,domain):cap;
            return want<limit?want:limit;
        }
#endif
        unsigned pct=light?(domain?40u:62u):0u;
        if(touch)pct=domain?65u:78u;
        if(heavy)pct=domain?78u:82u;
        if(boot || (busy && !heavy))pct=domain?74u:82u;
        unsigned want=unsigned(uint64_t(cap)*pct/100u);
        unsigned limit=warm?khz(1,domain):(domain?3250000u:3000000u);
        return want<limit?want:limit;
    }
#endif
};
struct CanoePerf {
    struct Opp { unsigned code,khz; };
    struct Domain {
        Opp table[128]{};
        unsigned count=0,cap=0,original=0,requested=0,current=0,rate=0;
        unsigned selected=0,ceiling=0,attributes=0,reads=0;
        bool owned=false,limits=false;
#ifdef HES_IDLE_POWER
        // This CPUCP channel is shared with the boot firmware. An observed
        // change outside our own request disables the optional low vote.
        unsigned initial=0;
        bool lowered=false,foreign=false;
#endif
        unsigned frequency(unsigned code) const {
            for(unsigned i=0;i<count;i++)if(table[i].code==code)return table[i].khz;
            return 0;
        }
    } cpu[2]{};
    unsigned rx[24]{},words=0,token=0,version=0,error=0,changes=0;
#ifdef HES_PRIME_FC
    enum FastState : unsigned { Unsupported, NoMessage, NoDescriptor, Unrecognized, Unmapped, Ready, Confirmed, Mismatch };
    FastState fast=Unsupported;
    unsigned fastWrites=0,fastRate=0;
    bool hasFast() const {return fast==Ready || fast==Confirmed;}
    // A matched negative status is a completed transaction. A bad token,
    // bad framing or timeout on this optional probe still poisons the channel.
    bool optionalReply(unsigned msg){
        if(error!=(0x300u|msg))return false;
        error=0;return true;
    }
    template<class IO> bool probePrime(IO &io){
        const auto &p=cpu[1];
        if(!p.limits || !(p.attributes&(1u<<27)) || !(p.attributes&(1u<<25)))return true;
        fast=NoMessage;
        if(!call(io,2,1,7))return optionalReply(2);
        if(words!=1 || !(rx[0]&1u))return true;
        fast=NoDescriptor;
        if(!call(io,11,2,1,7))return optionalReply(11);
        fast=Unrecognized;
        // PERF_DESCRIBE_FASTCHANNEL for Prime LEVEL_SET. Doorbell present,
        // log2(width in bytes)=2. Map only Canoe's fixed PDP1 register window.
        if(words!=11 || rx[0]!=5 || rx[1]>1000 || rx[2]!=0x1a980118 || rx[3] ||
           rx[4]!=4 || rx[5]!=0x1a98011c || rx[6] || rx[7]!=15 || rx[8] ||
           rx[9] || rx[10])return true;
        if(!io.openPrime()){fast=Unmapped;return true;}
        fastRate=rx[1];
        fast=Ready;return true;
    }
#endif
    bool fail(unsigned n){if(!error)error=n;return false;}
    template<class IO> bool call(IO &io,unsigned id,unsigned n=0,unsigned d=0,unsigned arg=0){
        if(error)return false;
        if(io.read(4)!=1)return fail(0x100|id);
        unsigned h=((++token&1023)<<18)|(0x13<<10)|id;
        io.write(4,0);io.write(16,0);io.write(20,4+4*n);io.write(24,h);
        if(n)io.write(28,d);
        if(n>1)io.write(32,arg);
        io.ring();
        for(unsigned i=0;i<1000;i++){
            unsigned st=io.read(4);
            if(!st){io.delay(10);continue;}
            unsigned len=io.read(20);
            if(st!=1 || io.read(24)!=h || len<8 || len>128 || (len&3))return fail(0x200|id);
            if(io.read(28))return fail(0x300|id);
            if((len-8)/4>sizeof(rx)/sizeof(rx[0]))return fail(0x200|id);
            words=(len-8)/4;
            for(unsigned k=0;k<words;k++)rx[k]=io.read(32+4*k);
            return true;
        }
        return fail(0x400|id);
    }
    template<class IO> bool probe(IO &io){
        if(!call(io,0) || words!=1 || (rx[0]>>16)!=4)return fail(1);
        version=rx[0];
        if(!call(io,1) || !words || (rx[0]&65535)<2)return fail(2);
        for(unsigned d=0;d<2;d++){
            Domain &a=cpu[d];
            if(!call(io,3,1,d) || words<8 || !(rx[0]&(1u<<30)) || !rx[2] || !rx[3])return fail(3);
            a.attributes=rx[0];
            bool indexed=rx[0]&(1u<<25);
            a.limits=rx[0]>>31;
            unsigned freq=rx[2],level=rx[3];
            a.rate=rx[1]&65535;
            a.cap=freq<4500000?freq:4500000;
            unsigned left=0;
            do {
                if(!call(io,4,2,d,a.count) || !words)return fail(4);
                unsigned n=rx[0]&65535,remaining=rx[0]>>16;
                if(!n || n>4 || words!=1+n*5 || a.count+n+remaining>128 ||
                   (left && left!=n+remaining))return fail(5);
                for(unsigned j=0;j<n;j++){
                    auto p=rx+1+5*j;
                    unsigned code=indexed?p[4]:p[0];
                    uint64_t khz=indexed?p[3]:uint64_t(p[0])*freq/level;
                    if(!khz || khz>0xffffffffu || a.frequency(code))return fail(6);
                    a.table[a.count++]={code,unsigned(khz)};
                }
                left=remaining;
            }while(left);
            if(!get(io,d))return false;
#ifdef HES_IDLE_POWER
            a.initial=a.current;
#endif
        }
#ifdef HES_PRIME_FC
        return probePrime(io);
#else
        return true;
#endif
    }
    template<class IO> bool get(IO &io,unsigned d){
        if(!call(io,8,1,d) || words!=1 || !cpu[d].frequency(rx[0]))return fail(8);
        ++cpu[d].reads;cpu[d].current=rx[0];return true;
    }
    // Normal activity may only raise an existing level. In the optional
    // idle profile, a verified stationary panel permits a reversible vote.
    template<class IO> bool update(IO &io,unsigned d,unsigned target
#ifdef HES_IDLE_POWER
                                   ,bool rest=false
#endif
                                   ){
        Domain &a=cpu[d];
        if(!target)a.selected=0;
#ifdef HES_IDLE_POWER
        rest=rest && !target && a.limits && !a.foreign;
        if(!target && !a.owned && !rest)return true;
#else
        if(!target && !a.owned)return true;
#endif
        if(!get(io,d))return false;
#ifdef HES_IDLE_POWER
        if(a.current!=(a.owned?a.requested:a.initial)){
            a.foreign=true;
            a.lowered=false;
            rest=false;
        }
#endif
        if(a.owned && a.current!=a.requested){a.owned=false;return true;}
        if(!a.owned)a.original=a.current;
        unsigned bound=target<a.cap?target:a.cap;
        unsigned low=0,high=~0u;
        if(a.limits){
            if(!call(io,6,1,d) || words<2)return fail(9);
            if(rx[0]!=~0u && !(high=a.frequency(rx[0])))return fail(10);
            if(rx[1] && !(low=a.frequency(rx[1])))return fail(11);
        }
        if(bound>high)bound=high;
        unsigned next=a.original,best=a.frequency(next);
#ifdef HES_IDLE_POWER
        // Baldur fix26 uses the lowest available OPP. Scan by actual kHz
        // rather than assuming SCMI level codes start at zero or are sorted.
        // Keep the original readback as the restore point across UI boosts.
        if(rest && a.original==a.initial){
            for(unsigned i=0;i<a.count;i++){
                const auto p=a.table[i];
                if(p.khz>=384000 && p.khz>=low && p.khz<=high &&
                   p.khz<=a.cap && p.khz<best){best=p.khz;next=p.code;}
            }
        }
#endif
        for(unsigned i=0;i<a.count;i++){
            auto p=a.table[i];
            if(p.khz>best && p.khz<=bound){best=p.khz;next=p.code;}
        }
        a.selected=target?best:0;
        a.ceiling=high<a.cap?high:a.cap;
        if(best<low || best>high || next==a.current)return true;
        unsigned wait=a.rate>200?a.rate:200;
#ifdef HES_PRIME_FC
        const bool useFast=d==1 && hasFast();
        if(useFast){
            io.setPrime(next);++fastWrites;
            if(wait<fastRate)wait=fastRate;
        }else
#endif
        if(!call(io,7,2,d,next))return false;
        ++changes;
        a.requested=next;
        a.owned=next!=a.original;
        io.delay(wait);
        if(!get(io,d))return false;
#ifdef HES_PRIME_FC
        if(useFast){
            // Allow a single settling read. Never follow an unconfirmed
            // vote with a second doorbell or claim an unseen frequency.
            if(a.current!=next){
                io.delay(1000);
                if(!get(io,d))return false;
            }
            fast=a.current==next?Confirmed:Mismatch;
        }
#endif
        if(a.current!=next)a.owned=false;
#ifdef HES_IDLE_POWER
        if(a.current!=next)a.foreign=true;
        a.lowered=a.owned && best<a.frequency(a.original);
#endif
        return true;
    }
    template<class IO> bool apply(IO &io,unsigned mode){
        unsigned targets[2]{};
        for(unsigned d=0;d<2;d++){
            // Iceland light GPU floors by domain. HES uses frequency ratios
            // because SCMI level codes need not be consecutive or ordered.
            unsigned target=CanoeGovernor::khz(1,d);
            if(mode==3){
                unsigned light=cpu[d].cap*(d?40u:62u)/100u;
                if(light<target)target=light;
            }else if(mode!=1 && mode!=4+d)target=0;
            targets[d]=target;
        }
        return applyTargets(io,targets);
    }
    template<class IO> bool applyTargets(IO &io,const unsigned (&targets)[2],unsigned mask=3
#ifdef HES_IDLE_POWER
                                         ,unsigned restMask=0
#endif
                                         ){
        for(unsigned d=0;d<2;d++){
            if(!(mask&(1u<<d)))continue;
            if(update(io,d,targets[d]
#ifdef HES_IDLE_POWER
                      ,(restMask&(1u<<d))!=0
#endif
                      ))continue;
            // A matched SCMI status reply releases the channel. A timeout,
            // stale token or channel fault must never be followed by a send.
            if((error>>8)==3){
                unsigned reason=error;
                error=0;
                for(unsigned i=0;i<2;i++)if(cpu[i].owned && !update(io,i,0))break;
                if(!error)error=reason;
            }
            return false;
        }
        return true;
    }
};
}
