// Only the gated primary presenter writes this state. Keep the pending
// generation and clocks, never a surface, request pointer or pixel address.
extern "C" {
extern volatile uint64_t native_adreno_cache_stats[5],native_adreno_maint_phase[8][2];
extern volatile uint64_t native_adreno_obs3_stats[2][26],native_adreno_maint_kind[8][3],native_adreno_maint_walk[8];
extern volatile uint32_t native_adreno_io_coherent,native_adreno_owned_coherent;
extern volatile unsigned hes_ws_submit_ok;
extern unsigned hes_dpu_counts[7];
#ifdef HES_TAP_FLOW
extern uint64_t hes_press_tick;
extern uint64_t hes_drag_tick;
extern unsigned hes_drag_epoch;
#ifdef HES_CLICK_TIMING
uint64_t hes_cpu_click_tick();
#ifdef HES_CLICK_DETAIL
bool hes_click_gpu(uint64_t,uint64_t,uint64_t,unsigned *);
uint64_t hes_click_system(uint64_t,unsigned *,uint64_t *);
#ifdef HES_CLICK_WAITS
bool hes_click_read(uint64_t,char *);
#endif
#endif
#endif
#endif
#ifdef HES_RETIRE_VOTES
extern unsigned hes_retire_votes[5];
#endif
#ifdef HES_ASYNC_CLIENT
extern unsigned hes_client_async_issued;
#endif
#ifdef HES_WS_TIMING
void hes_ws_gpu_window(unsigned,unsigned,unsigned);
#endif
#ifdef HES_ASYNC_GMU
extern uint64_t hes_async_stats[13];
extern unsigned hes_gmu_worker_stats[4];
#endif
#ifdef HES_HFI_TIMING
extern uint64_t hes_hfi_stats[4];
extern unsigned hes_hfi_sequence;
#endif
#ifdef HES_FRAME_VOTE
extern uint64_t hes_gpu_frame_stamp;
extern unsigned hes_gpu_frame_samples;
#endif
}
struct HesFrameFlow {
    struct Pending {
        uint64_t seq,validated,begin,programmed;
        unsigned backing,hz;
#ifdef HES_FRAME_VOTE
        bool waitedForProducer=false;
#endif
    } pending;
    struct Totals {
        uint64_t ticks,kib,submit,complete;
        unsigned ws,edges,flags;
        static Totals read(){
            // NativeAdrenoMemory.h phases Submit=3, Complete=5, in KiB.
            // Global counters include unrelated jobs and overlap the display.
            return {__atomic_load_n(native_adreno_cache_stats,__ATOMIC_RELAXED),
                    __atomic_load_n(native_adreno_cache_stats+1,__ATOMIC_RELAXED)>>10,
                    __atomic_load_n(&native_adreno_maint_phase[3][1],__ATOMIC_RELAXED),
                    __atomic_load_n(&native_adreno_maint_phase[5][1],__ATOMIC_RELAXED),
                    __atomic_load_n(&hes_ws_submit_ok,__ATOMIC_RELAXED),
                    __atomic_load_n(hes_dpu_counts+1,__ATOMIC_RELAXED),
                    unsigned(native_adreno_io_coherent!=0)|(unsigned(native_adreno_owned_coherent!=0)<<1)};
        }
    } base;
#ifdef HES_RETIRE_VOTES
    unsigned retireBase[5];
#endif
#ifdef HES_ASYNC_CLIENT
    unsigned clientBase;
#endif
#ifndef HES_GPU_FAST_SUBMIT
    // NativeAdrenoVm counters behind the per-window MAINT markers. They name
    // mapping kinds and manifest fallbacks without any address or pixel.
    struct Maint {
        uint64_t obs[2][6],reason[2][9],kinds[7],walk[5];
        static uint64_t ld(const volatile uint64_t *p){
            return __atomic_load_n(p,__ATOMIC_RELAXED);
        }
        static Maint read(){
            Maint m{};
            for(unsigned s=0;s<2;++s){
                const volatile uint64_t *o=native_adreno_obs3_stats[s];
                m.obs[s][0]=ld(o+0);   // submissions counted by obs3
                m.obs[s][1]=ld(o+2);   // complete manifests
                m.obs[s][2]=ld(o+12);  // actual submission KiB
                m.obs[s][3]=ld(o+13);  // scoped submission KiB
                m.obs[s][4]=ld(o+16);  // actual completion KiB
                m.obs[s][5]=ld(o+17);  // scoped completion KiB
                for(unsigned i=0;i<9;++i)m.reason[s][i]=ld(o+3+i);
            }
            for(unsigned k=0;k<7;++k)m.kinds[k]=ld(&native_adreno_maint_kind[k][1]);
            for(unsigned i=0;i<5;++i)m.walk[i]=ld(&native_adreno_maint_walk[i]);
            return m;
        }
    };
#endif
#ifdef HES_ASYNC_GMU
    uint64_t asyncBase[13];
#endif
#ifdef HES_HFI_TIMING
    uint64_t hfiBase[4];
    bool hfiKnown;
    static bool readHfi(uint64_t *values){
        const unsigned seq=__atomic_load_n(&hes_hfi_sequence,__ATOMIC_ACQUIRE);
        if(seq&1u)return false;
        for(unsigned i=0;i<4;++i)values[i]=__atomic_load_n(hes_hfi_stats+i,__ATOMIC_RELAXED);
        __atomic_thread_fence(__ATOMIC_ACQUIRE);
        return seq==__atomic_load_n(&hes_hfi_sequence,__ATOMIC_RELAXED);
    }
#endif
    uint64_t first,last,sum[4];
    unsigned hz,backing,n,ready,depth,reused,paired,slow;
#ifdef HES_ASYNC_CLIENT
    unsigned over20,over33,longestUs;
    unsigned within10,run10,best10;
    // These fit in the padding before the 64-bit feedback counters.
    // Count the confirmed request once, never a failed claim or retry.
    uint16_t direct,snapshots;
    void source(bool gpuCopy,bool half){
        if(gpuCopy)++snapshots;
        else ++direct;
        if(!half)++bgra;
    }
#endif

    static uint64_t ns(uint64_t ticks){
        uint64_t t=0;
        absolutetime_to_nanoseconds(ticks,&t);
        return t;
    }
#ifdef HES_FRAME_VOTE
    // Only successful latches count. Several command buffers issued for
    // one UI frame cannot turn an isolated redraw into a frame streak.
    uint64_t doneBase,workBase,waitBase;
    unsigned streak,matched,renewals,voteBase;
    void sampleFrame(uint64_t now,const Pending &p){
        const uint64_t span=now-last;
        const auto done=__atomic_load_n(hes_async_stats+1,__ATOMIC_RELAXED);
        const auto work=__atomic_load_n(hes_async_stats+3,__ATOMIC_RELAXED);
        const auto wait=__atomic_load_n(hes_async_stats+5,__ATOMIC_RELAXED);
        const uint64_t count=done-doneBase,elapsed=work-workBase,blocked=wait-waitBase;
        doneBase=done;workBase=work;waitBase=wait;
        // Validation can precede GPU completion. For an already queued
        // head require a producer retry on this exact swap plus a material
        // delay before acquiring the source. A ready queue alone, or time
        // waiting for the panel, cannot qualify. Multiple outstanding jobs
        // can overlap. Never add their duration to the WaitFence interval.
        const bool queued=p.validated<=last;
        if(queued && (!p.waitedForProducer || ns(p.begin-last)<4000000)){
            streak=0;
            return;
        }
        const auto interval=ns(span);
        // On HES, busy compositor frames can take 50-80 ms. Do not drop
        // the vote at 22 fps when BOTH measurements still explain at least
        // half the delay. A slow app or an idle gap cannot qualify by time.
        const bool longWait=interval>45000000 &&
            (interval>90000000 || elapsed<span/2 || blocked<span/2);
        const auto maxWork=queued && count>1 ? span*2 : span;
        if((hz!=90 && hz!=120 && hz!=165 && hz!=185 && hz!=240) || interval<1500000000u/hz || longWait ||
           !count || count>4 || elapsed>maxWork || blocked>span*2 ||
           elapsed<span/5 || ns(elapsed)<4000000 || ns(blocked)<3000000){
            streak=0;
            return;
        }
        ++matched;
        if(streak<3)++streak;
        if(streak==3){
            ++renewals;
            __atomic_store_n(&hes_gpu_frame_stamp,now,__ATOMIC_RELEASE);
        }
    }
#endif
#ifdef HES_ASYNC_GMU
    unsigned workerBase[4];
#endif
#ifdef HES_ASYNC_CLIENT
    unsigned bgra;
#endif
#ifdef HES_TAP_FLOW
    uint64_t pendingPress;
    uint64_t dragTicks=0,dragPhases[4]{};
    uint64_t dragSlowPhases[4]{};
    unsigned dragOverBudget=0;
    unsigned dragEpoch=0,dragCount=0,dragLate=0,dragPeak=0,dragShort=0;
    bool moving=false;
    // Both ends of the interval must be near a delivered move on the
    // same drag. A stationary hold and post-lift animation time out.
    // Include slow intervals as long as motion is live at both ends.
    bool dragInterval(uint64_t now){
        const auto epoch=__atomic_load_n(&hes_drag_epoch,__ATOMIC_ACQUIRE);
        const auto tick=__atomic_load_n(&hes_drag_tick,__ATOMIC_ACQUIRE);
        const bool live=tick && tick<=now && ns(now-tick)<=40000000 &&
                        epoch==__atomic_load_n(&hes_drag_epoch,__ATOMIC_ACQUIRE);
        const bool valid=live && moving && dragEpoch==epoch;
        moving=live;dragEpoch=epoch;
        return valid;
    }
    void reportDrag(unsigned a,unsigned b) const {
        if(dragCount<8)return;
        char line[96];
        unsigned avg[4];
        for(unsigned i=0;i<4;i++)avg[i]=unsigned(ns(dragPhases[i])/(1000ull*dragCount));
        const int len=snprintf(line,sizeof line,"MARK DPU DRAG %x %x %x %x %x %x %x %x %x %x %x %x",
            a,b,hz,dragCount,unsigned(ns(dragTicks)/1000),dragShort,dragLate,dragPeak,
            avg[0],avg[1],avg[2],avg[3]);
        // Keep the legacy record intact on overflow. This subset measures
        // intervals over 10 ms, independently of the physical refresh rate.
        const unsigned slow=dragCount-dragShort;
        if(slow && len>0 && unsigned(len)<sizeof line){
            for(unsigned i=0;i<4;i++)avg[i]=unsigned(ns(dragSlowPhases[i])/(1000ull*slow));
            const unsigned room=sizeof line-unsigned(len);
            int extra=snprintf(line+len,room," x%x/%x/%x/%x/%x",dragOverBudget,avg[0],avg[1],avg[2],avg[3]);
            if(extra<=0 || unsigned(extra)>=room)line[len]=0;
        }
        if(len>0 && unsigned(len)<sizeof line)hes_record(line);
    }
#ifdef HES_CLICK_TIMING
#ifdef HES_CLICK_DETAIL
    struct Detail {
        unsigned index,offset,gpu[8],held,commands,pages,service[3];
        uint64_t policy;
        bool hardware;
        void emit(uint64_t up)const{
            char line[96];
            const auto us=(unsigned long long)(ns(up)/1000);
            if(hardware){
                const int n=snprintf(line,sizeof line,"MARK DPU PATH %llx %x %x %x %x %x %x %x %x %x %x",
                    us,index,offset,gpu[0],gpu[1],gpu[2],gpu[3],gpu[4],gpu[5],gpu[6],gpu[7]);
                if(n>0 && unsigned(n)<sizeof line)hes_record(line);
            }
            const int len=snprintf(line,sizeof line,"MARK DPU TASK %llx %x %x %x %x %x %llx %x %x %x",
                us,index,offset,held,commands,pages,(unsigned long long)policy,
                service[0],service[1],service[2]);
            if(len>0 && unsigned(len)<sizeof line)hes_record(line);
        }
    };
#endif
    // Observe one opening burst on the gated primary presenter. A press
    // can already have been consumed before a click takes effect on lift.
    // Exclude stale requests validated before lift and sparse idle frames.
    // Nothing in the display or GPU policy depends on this measurement.
    static void recordClick(const Pending &p,uint64_t now){
        struct Sample {
            uint64_t up,last,worst;
            unsigned hz,count,miss,initial[4],tail[4];
#ifdef HES_CLICK_DETAIL
            Detail details[2];
            unsigned io[2];
            uint64_t stats[3];
#endif
        };
        static Sample sample{};
        const auto up=hes_cpu_click_tick();
        if(!up || p.validated<up || now<=up || ns(now-up)>250000000ull)return;
        if(up!=sample.up){
            sample={};sample.up=sample.last=up;sample.hz=p.hz;
        }
        if(sample.count>=9 || p.hz!=sample.hz || p.begin<sample.last || now<=sample.last)return;
        const auto span=now-sample.last;
#ifdef HES_CLICK_DETAIL
        unsigned v[5]{};
        const auto policy=hes_click_system(up,v,sample.count?nullptr:sample.stats);
        uint64_t counters[3];
        for(unsigned i=0;i<3;i++)
            counters[i]=__atomic_load_n(hes_async_stats+(i==2?8u:i+4u),__ATOMIC_RELAXED);
        if(up!=hes_cpu_click_tick())return;
        if(!sample.count){sample.io[0]=v[1];sample.io[1]=v[2];}
#endif
        if(!sample.count || span>sample.worst){
            const auto available=p.validated>sample.last?p.validated:sample.last;
            auto *us=sample.count?sample.tail:sample.initial;
            us[0]=unsigned(ns(available-sample.last)/1000);
            us[1]=unsigned(ns(p.begin-available)/1000);
            us[2]=unsigned(ns(p.programmed-p.begin)/1000);
            us[3]=unsigned(ns(now-p.programmed)/1000);
#ifdef HES_CLICK_DETAIL
            auto &detail=sample.details[sample.count?1:0];
            detail.index=sample.count;detail.offset=unsigned(ns(sample.last-up)/1000);
            detail.held=v[0];detail.commands=v[3]-sample.io[0];detail.pages=v[4]-sample.io[1];
            detail.policy=policy;
            // Wall time in driver calls completed during this interval.
            // These can overlap one another and the GPU. Never sum them.
            for(unsigned i=0;i<3;i++)
                detail.service[i]=unsigned(ns(counters[i]-sample.stats[i])/1000);
            detail.hardware=hes_click_gpu(sample.last,available,now,detail.gpu);
#endif
            if(sample.count)sample.worst=span;
        }
#ifdef HES_CLICK_DETAIL
        sample.io[0]=v[3];sample.io[1]=v[4];
        for(unsigned i=0;i<3;i++)sample.stats[i]=counters[i];
#endif
        if(sample.count && ns(span)>10000000ull)++sample.miss;
        sample.last=now;
        if(++sample.count!=9)return;
        char line[96];
        const auto *a=sample.initial,*b=sample.tail;
        const int len=snprintf(line,sizeof line,"MARK DPU CLICK %x %x %x %x %x %x %x %x %x %x %x %x",
            unsigned(ns(up)/1000000),sample.hz,a[0],a[1],a[2],a[3],sample.miss,
            unsigned(ns(now-up)/1000),b[0],b[1],b[2],b[3]);
        if(len>0 && unsigned(len)<sizeof line)hes_record(line);
#ifdef HES_CLICK_DETAIL
        for(const auto &d:sample.details)d.emit(up);
#ifdef HES_CLICK_WAITS
        // The ninth latch already closes the window. Add at most one
        // bounded report, only when a frame exceeded the 20 ms budget.
        char roles[61];
        if((ns(sample.worst)>=20000000ull || a[0]+a[1]+a[2]+a[3]>=20000) && hes_click_read(up,roles)){
            const int size=snprintf(line,sizeof line,"MARK DPU WAITS %llx b%.60s",
                (unsigned long long)(ns(up)/1000),roles);
            if(size>0 && unsigned(size)<sizeof line)hes_record(line);
        }
#endif
#endif
    }
#endif
    void recordFirst(const Pending &p,uint64_t now) const {
        // The first confirmed transfer can predate a touch. Flag it,
        // never charge time before the press to this sample.
        const auto press=pendingPress;
        if(!press || press>p.programmed)return;
        const auto span=ns(now-press);
        if(span<25000000ull || span>1500000000ull)return;
        const uint64_t readyAt=p.validated>press?p.validated:press;
        const uint64_t beginAt=p.begin>press?p.begin:press;
        const unsigned flags=(p.validated<press?1u:0u) | (p.waitedForProducer?2u:0u);
        char msg[96];
        const int len=snprintf(msg,sizeof(msg),"MARK DPU TAP %x %x %x %x %x %x",
            unsigned(ns(press)/1000000),unsigned(ns(readyAt-press)/1000),
            unsigned(ns(beginAt-readyAt)/1000),unsigned(ns(p.programmed-beginAt)/1000),
            unsigned(ns(now-p.programmed)/1000),flags);
        if(len>0 && unsigned(len)<sizeof(msg))hes_record(msg);
    }
#endif
    void reset(){
#ifdef HES_FRAME_VOTE
        if(last)__atomic_store_n(&hes_gpu_frame_stamp,0ull,__ATOMIC_RELEASE);
#endif
        *this={};
    }
    void offer(uint64_t seq,uint64_t validated,uint64_t begin,uint64_t programmed,
               unsigned id,unsigned rate){
        if(pending.seq)reset();
        pending={seq,validated,begin,programmed,id,rate};
#ifdef HES_TAP_FLOW
        pendingPress=__atomic_load_n(&hes_press_tick,__ATOMIC_ACQUIRE);
#endif
    }
    void start(uint64_t now,const Pending &p,bool continuing=false){
#ifdef HES_FRAME_VOTE
        const unsigned carry=continuing?streak:0;
#endif
        if(continuing)*this={};
        else reset();
        first=last=now;
#ifdef HES_TAP_FLOW
        dragInterval(now);
#endif
#ifdef HES_WS_TIMING
        if(!continuing)hes_ws_gpu_window(0,0,0);
#endif
        backing=p.backing;
        hz=p.hz;
        base=Totals::read();
#ifdef HES_RETIRE_VOTES
        for(unsigned i=0;i<5;i++)
            retireBase[i]=__atomic_load_n(hes_retire_votes+i,__ATOMIC_RELAXED);
#endif
#ifdef HES_ASYNC_CLIENT
        clientBase=__atomic_load_n(&hes_client_async_issued,__ATOMIC_RELAXED);
#endif
#ifdef HES_HFI_TIMING
        hfiKnown=readHfi(hfiBase);
#endif
#ifndef HES_GPU_FAST_SUBMIT
        maint=Maint::read();
#endif
#ifdef HES_ASYNC_GMU
        for(unsigned i=0;i<13;++i)asyncBase[i]=__atomic_load_n(hes_async_stats+i,__ATOMIC_RELAXED);
        for(unsigned i=0;i<4;++i)workerBase[i]=__atomic_load_n(hes_gmu_worker_stats+i,__ATOMIC_RELAXED);
#endif
#ifdef HES_FRAME_VOTE
        streak=carry;
        doneBase=asyncBase[1];workBase=asyncBase[3];waitBase=asyncBase[5];
        voteBase=__atomic_load_n(&hes_gpu_frame_samples,__ATOMIC_RELAXED);
#endif
    }
#ifndef HES_GPU_FAST_SUBMIT
    // Per-window attribution for diagnostic builds: which submission kinds
    // and manifest fallbacks asked the driver for CPU cache maintenance.
    void reportMaint(unsigned a,unsigned b){
        const Maint now=Maint::read();
        char msg[96];
        for(unsigned s=0;s<2;++s){
            uint64_t d[6];
            bool any=false;
            for(unsigned i=0;i<6;++i){d[i]=now.obs[s][i]-maint.obs[s][i];any|=d[i]!=0;}
            if(!any)continue;
            int len=snprintf(msg,sizeof(msg),"MARK DPU OBS3 %x %x %x %x %x %x %x %x %x %x",
                             a,b,n,s,(unsigned)d[0],(unsigned)d[1],(unsigned)d[2],
                             (unsigned)d[3],(unsigned)d[4],(unsigned)d[5]);
            if(len>0 && unsigned(len)<sizeof(msg))hes_record(msg);
            unsigned rc[9];
            bool rany=false;
            for(unsigned i=0;i<9;++i){
                rc[i]=(unsigned)(now.reason[s][i]-maint.reason[s][i]);
                rany|=rc[i]!=0;
            }
            if(rany){
                len=snprintf(msg,sizeof(msg),"MARK DPU OBS3R %x %x %x %x %x %x %x %x %x %x %x %x %x",
                             a,b,n,s,rc[0],rc[1],rc[2],rc[3],rc[4],rc[5],rc[6],rc[7],rc[8]);
                if(len>0 && unsigned(len)<sizeof(msg))hes_record(msg);
            }
        }
        unsigned kd[7];
        bool kany=false;
        for(unsigned k=0;k<7;++k){
            kd[k]=(unsigned)(now.kinds[k]-maint.kinds[k]);
            kany|=kd[k]!=0;
        }
        if(kany){
            const int len=snprintf(msg,sizeof(msg),"MARK DPU KIND %x %x %x %x %x %x %x %x %x %x",
                                   a,b,n,kd[0],kd[1],kd[2],kd[3],kd[4],kd[5],kd[6]);
            if(len>0 && unsigned(len)<sizeof(msg))hes_record(msg);
        }
        unsigned wd[5];
        bool wany=false;
        for(unsigned i=0;i<5;++i){
            wd[i]=(unsigned)(now.walk[i]-maint.walk[i]);
            wany|=wd[i]!=0;
        }
        if(wany){
            const int len=snprintf(msg,sizeof(msg),"MARK DPU WALK %x %x %x %x %x %x %x %x",
                                   a,b,n,wd[0],wd[1],wd[2],wd[3],wd[4]);
            if(len>0 && unsigned(len)<sizeof(msg))hes_record(msg);
        }
    }
#endif
    void confirm(uint64_t seq,uint64_t now,unsigned validatedCount){
        const Pending p=pending;
        pending={};
        if(!seq || seq!=p.seq || !p.validated || p.validated>p.begin ||
           p.begin>p.programmed || p.programmed>now || (p.hz!=60 && p.hz!=90 && p.hz!=120 && p.hz!=165 && p.hz!=185 && p.hz!=240) ||
           !validatedCount || validatedCount>8){
            reset();return;
        }
#ifdef HES_TAP_FLOW
        if(pendingPress)recordFirst(p,now);
#ifdef HES_CLICK_TIMING
        recordClick(p,now);
#endif
#endif
        if(!last || last>=now || last>p.begin || hz!=p.hz ||
           ns(now-last)>500000000ull || n>=4096){
            start(now,p);return;
        }
#ifdef HES_FRAME_VOTE
        sampleFrame(now,p);
#endif
        // Disjoint intervals. A request already validated at the preceding
        // confirmation contributes zero to the first interval, never a debt.
        const uint64_t available=p.validated>last?p.validated:last;
        sum[0]+=available-last;
        sum[1]+=p.begin-available;
        sum[2]+=p.programmed-p.begin;
        sum[3]+=now-p.programmed;
        ++n;
        ready+=p.validated<=last;
        depth+=validatedCount>1;
        if(p.backing && backing){++paired;reused+=p.backing==backing;}
        const auto gapNs=ns(now-last);
#ifdef HES_TAP_FLOW
        if(dragInterval(now)){
            ++dragCount;
            dragTicks+=now-last;
            dragPhases[0]+=available-last;
            dragPhases[1]+=p.begin-available;
            dragPhases[2]+=p.programmed-p.begin;
            dragPhases[3]+=now-p.programmed;
            if(gapNs<=10000000)++dragShort;
            else {
                // Prior confirmation is a reference point, not an assumed
                // TE timestamp. Never count a predicted edge as a frame.
                dragOverBudget+=ns(p.programmed-last)*hz>=1000000000ull;
                dragSlowPhases[0]+=available-last;
                dragSlowPhases[1]+=p.begin-available;
                dragSlowPhases[2]+=p.programmed-p.begin;
                dragSlowPhases[3]+=now-p.programmed;
            }
            dragLate+=gapNs>=20000000;
            if(gapNs/1000>dragPeak)dragPeak=unsigned(gapNs/1000);
        }
#endif
        slow+=gapNs>=50000000ull;
#ifdef HES_ASYNC_CLIENT
        // A high mean can conceal alternating short and long intervals.
        over20+=gapNs>=20000000ull;
        over33+=gapNs>=33333334ull;
        // Count only adjacent, confirmed transfers. A retry, an extra
        // panel edge or an early producer notification contributes zero.
        if(gapNs<=10000000ull){
            ++within10;
            if(++run10>best10)best10=run10;
        }else run10=0;
        if(gapNs/1000>longestUs)longestUs=unsigned(gapNs/1000);
#endif
        last=now;backing=p.backing;
        if(ns(now-first)<4000000000ull || n<8)return;
        const Totals end=Totals::read();
        const unsigned a=unsigned(ns(first)/1000000),b=unsigned(ns(now)/1000000);
        unsigned us[4];
        for(unsigned i=0;i<4;++i)us[i]=unsigned(ns(sum[i])/(1000ull*n));
        char msg[96];
        int len=snprintf(msg,sizeof(msg),"MARK DPU FLOW %x %x %x %x %x %x %x %x %x %x %x %x %x",
                         a,b,n,hz,us[0],us[1],us[2],us[3],ready,depth,paired,reused,slow);
#ifdef HES_ASYNC_CLIENT
        if(len>0 && unsigned(len)<sizeof(msg)){
            const auto room=sizeof(msg)-unsigned(len);
            const int extra=snprintf(msg+len,room," j%x/%x/%x",over20,over33,longestUs);
            if(extra<=0 || unsigned(extra)>=room)msg[len]=0;
            else if(unsigned(direct)+snapshots==n){
                // Omit this suffix for legacy CPU paths and incomplete data.
                const auto used=unsigned(len+extra);
                const int path=snprintf(msg+used,sizeof(msg)-used," d%x/%x",unsigned(direct),bgra);
                if(path<=0 || unsigned(path)>=sizeof(msg)-used)msg[used]=0;
                else {
                    const unsigned at=used+unsigned(path);
                    const int span=snprintf(msg+at,sizeof(msg)-at," s%x/%x",within10,best10);
                    if(span<=0 || unsigned(span)>=sizeof(msg)-at)msg[at]=0;
                }
            }
        }
#endif
        if(len>0 && unsigned(len)<sizeof(msg))hes_record(msg);
        if(base.flags==end.flags && end.ticks>=base.ticks && end.kib>=base.kib &&
           end.submit>=base.submit && end.complete>=base.complete &&
           end.ws>=base.ws && end.edges>=base.edges){
            len=snprintf(msg,sizeof(msg),"MARK DPU LOAD %x %x %x %x %x %x %llx %llx %llx %llx",
                         a,b,n,end.edges-base.edges,end.ws-base.ws,end.flags,
                         (unsigned long long)(ns(end.ticks-base.ticks)/1000),
                         (unsigned long long)(end.kib-base.kib),
                         (unsigned long long)(end.submit-base.submit),
                         (unsigned long long)(end.complete-base.complete));
#ifdef HES_RETIRE_VOTES
            // Append to the existing packet. Keep the original LOAD intact
            // if a reset or a concurrent completion cut through the snapshot.
            unsigned gpu[5];
            for(unsigned i=0;i<5;i++)
                gpu[i]=__atomic_load_n(hes_retire_votes+i,__ATOMIC_RELAXED)-retireBase[i];
            const uint64_t jobs=uint64_t(gpu[0])+gpu[1]+gpu[2]+gpu[3];
            if(jobs && jobs<=65535 && gpu[4]<=jobs && len>0 && unsigned(len)<sizeof(msg)){
                const unsigned room=sizeof(msg)-unsigned(len);
                int extra=snprintf(msg+len,room," g%x/%x/%x/%x/%x",
                                   gpu[0],gpu[1],gpu[2],gpu[3],gpu[4]);
                if(extra<=0 || unsigned(extra)>=room)msg[len]=0;
#ifdef HES_ASYNC_CLIENT
                else {
                    // Up to three client submissions can span a sample edge.
                    const auto clients=__atomic_load_n(&hes_client_async_issued,__ATOMIC_RELAXED)-clientBase;
                    if(clients<=65535 && clients<=jobs+3){
                        auto tail=msg+len+extra;
                        const auto available=room-unsigned(extra);
                        const int more=snprintf(tail,available," c%x",clients);
                        if(more<=0 || unsigned(more)>=available)*tail=0;
                    }
                }
#endif
            }
#endif
            if(len>0 && unsigned(len)<sizeof(msg))hes_record(msg);
        }
#ifdef HES_ASYNC_GMU
        // Per-confirmation time, summed across client threads. These spans
        // overlap each other and the presentation intervals above.
        unsigned v[13];
        for(unsigned i=0;i<13;++i){
            const auto delta=__atomic_load_n(hes_async_stats+i,__ATOMIC_RELAXED)-asyncBase[i];
            v[i]=unsigned(i<3 || i==6 || (i>=9 && i<=11)?delta:ns(delta)/(1000ull*n));
        }
        len=snprintf(msg,sizeof(msg),"MARK DPU ASYNC %x %x %x %x %x %x %x %x %x %x %x %x",
                     a,b,n,v[0],v[1],v[2],v[3],v[4],v[5],v[6],v[7],v[8]);
#ifdef HES_HFI_TIMING
        // Keep the existing USB packet count and the full legacy record.
        // The two means below use matched edges, not displayed frames.
        uint64_t irq[4];
        if(len>0 && unsigned(len)<sizeof(msg) && hfiKnown && readHfi(irq)){
            for(unsigned i=0;i<4;++i)irq[i]-=hfiBase[i];
            if(irq[0] && irq[0]<=v[1] && irq[3]<=irq[0]){
                const unsigned room=sizeof(msg)-unsigned(len);
                const int extra=snprintf(msg+len,room," i%x/%x/%x/%x",unsigned(irq[0]),
                    unsigned(ns(irq[1])/(irq[0]*1000)),unsigned(ns(irq[2])/(irq[0]*1000)),unsigned(irq[3]));
                if(extra<=0 || unsigned(extra)>=room)msg[len]=0;
            }
        }
#endif
        if(len>0 && unsigned(len)<sizeof(msg))hes_record(msg);
#ifdef HES_WS_TIMING
        hes_ws_gpu_window(a,b,n);
#endif
        if(v[9]){
            len=snprintf(msg,sizeof(msg),"MARK DPU YIELD %x %x %x %x %x %x %x",
                         a,b,n,v[9],v[10],v[11],v[12]);
            // Keep the legacy prefix intact if there is no room for the
            // optional, complete four-counter suffix.
            if(len>0 && unsigned(len)<sizeof(msg)){
                unsigned w[4];
                for(unsigned i=0;i<4;++i)
                    w[i]=__atomic_load_n(hes_gmu_worker_stats+i,__ATOMIC_RELAXED)-workerBase[i];
                const unsigned room=sizeof(msg)-unsigned(len);
                const int extra=snprintf(msg+len,room," w%x/%x/%x/%x",w[0],w[1],w[2],w[3]);
                if(extra<=0 || unsigned(extra)>=room)msg[len]=0;
            }
            if(len>0 && unsigned(len)<sizeof(msg))hes_record(msg);
        }
#endif
#ifdef HES_FRAME_VOTE
        const auto samples=__atomic_load_n(&hes_gpu_frame_samples,__ATOMIC_RELAXED)-voteBase;
        if(matched || samples){
            len=snprintf(msg,sizeof msg,"MARK DPU PRESSURE %x %x %x %x %x %x",
                         a,b,n,matched,renewals,samples);
            if(len>0 && unsigned(len)<sizeof(msg))hes_record(msg);
        }
#endif
#ifndef HES_GPU_FAST_SUBMIT
        reportMaint(a,b);
#endif
#ifdef HES_TAP_FLOW
        reportDrag(a,b);
#endif
        // Reporting does not interrupt the observed sequence of frames.
        start(now,p,true);
        base=end;
    }
#ifndef HES_GPU_FAST_SUBMIT
    Maint maint;
#endif
};
static HesFrameFlow hesFlow{};
