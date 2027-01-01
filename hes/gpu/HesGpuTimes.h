// SPDX-License-Identifier: MIT
#pragma once
#ifdef HES_GPU_PANEL_COST
extern "C" unsigned hes_hd224_rate();
#endif
#ifdef HES_CLICK_DETAIL
#include "HesClickGpu.h"
#endif

// KGSL hfi_ts_retire_cmd (F2H 133). The submission lock serializes this
// producer. The display loop reads aggregate counters once per FLOW window.
// Never persist addresses, buffers, or client IDs.
struct HesGpuTimes {
#ifdef HES_CLICK_DETAIL
    HesClickGpu clicks{};
    unsigned trace[4]{};
#endif
    struct Job { unsigned ts,level; bool desktop; } jobs[4]{};
    bool desktop=false;
    enum Field : unsigned {
        Seen, Valid, Queue, Run, Tail, Low, LowRun, Normal, NormalRun,
        High, HighRun, End, Host, Fields
    };
    unsigned seq=0;
    uint64_t totals[Fields]{};
    // The presenter already has a separate late-frame signal. Use
    // two costly, completed compositor jobs in a three-job window to avoid
    // waiting for three missed frames. The worker alone decides clock votes.
    uint64_t origin=0, originHost=0, lastEnd=0, lastHost=0, pressure=0;
    // Kept separate from the sustained two-of-three vote. One costly
    // completion can qualify a short post-tap burst, never a scroll boost.
    uint64_t singleCost=0;
    unsigned recent=0;
    bool calibrated=false;
    void clearDemand(){
        recent=0;
        __atomic_store_n(&pressure,0ull,__ATOMIC_RELEASE);
        __atomic_store_n(&singleCost,0ull,__ATOMIC_RELEASE);
    }
    void observeCost(uint64_t host,uint64_t end,uint64_t run,unsigned level){
        if(!originHost || host<lastHost || end<=lastEnd){
            clearDemand();
            calibrated=false;
            origin=end;originHost=host;
        }else{
            uint64_t ns=0;
            absolutetime_to_nanoseconds(host-originHost,&ns);
            if(ns>=500000000ull){
                const uint64_t ticks=end-origin;
                const uint64_t khz=ns<=5000000000ull && ticks<=110000000ull?
                    ticks*1000000ull/ns:0;
                calibrated=khz>=18240 && khz<=20160;
                origin=end;originHost=host;
            }
            absolutetime_to_nanoseconds(host-lastHost,&ns);
            if(ns>45000000ull || end-lastEnd>864000ull)clearDemand();
        }
        lastEnd=end;lastHost=host;
        if(!calibrated || !level || run>1728000ull){
            clearDemand();return;
        }
        // Preserve the fraction of a real refresh that qualifies as
        // expensive. The 19.2 MHz clock is independent of the panel.
        // At a measured 165 Hz use 3.273/2.364 ms instead of 4.5/3.25.
        // Retain the old threshold on a failed switch or a fallback.
        unsigned threshold=level==14?62400u:level==13?68160u:86400u;
#ifdef HES_GPU_PANEL_COST
        if(hes_hd224_rate()==165)threshold=(threshold*120u+164u)/165u;
#endif
        recent=((recent<<1) | unsigned(run>=threshold)) & 7u;
        if(run>=threshold)__atomic_store_n(&singleCost,host,__ATOMIC_RELEASE);
        if(recent & (recent-1u))__atomic_store_n(&pressure,host,__ATOMIC_RELEASE);
        else if(!recent)clearDemand();
    }

    void post(unsigned ts,unsigned status){
        // At most three jobs can be in flight on the single queue.
        jobs[ts&3]={ts,(status>>16)?0u:(status&255u),desktop};
#ifdef HES_CLICK_DETAIL
        trace[ts&3]=clicks.post(mach_absolute_time(),jobs[ts&3].level,desktop);
#endif
    }
    void add(unsigned i,uint64_t n){
        // Single writer. Use the same access width as the lockless reader.
        __atomic_store_n(totals+i,__atomic_load_n(totals+i,__ATOMIC_RELAXED)+n,__ATOMIC_RELAXED);
    }
    template<class Word>
    void retire(unsigned ts,unsigned words,Word word){
        auto &slot=jobs[ts&3];
        if(slot.ts!=ts || !ts)return;
        const bool ws=slot.desktop;
        slot.ts=0;
#ifndef HES_CLICK_DETAIL
        if(!ws)return;
#endif
        slot.desktop=false;
        if(ws){
            __atomic_fetch_add(&seq,1u,__ATOMIC_ACQ_REL);
            add(Seen,1);
        }
        bool valid=false;
        if(words==15){
            // The packet can cross the end of the HFI ring. Never cast a
            // volatile pair of 32-bit words to an aligned 64-bit pointer.
            const auto read=[&](unsigned i){return uint64_t(word(i))|(uint64_t(word(i+1))<<32);};
            const auto rb=read(4),sop=read(6),eop=read(8),done=read(10);
            if(rb && rb<=sop && sop<eop && eop<=done && done-rb<=19200000ull){
                valid=true;
                const auto host=mach_absolute_time();
#ifdef HES_CLICK_DETAIL
                clicks.retire(trace[ts&3],host,sop-rb,eop-sop,calibrated);
#endif
                if(!ws)return;
                add(Valid,1);
                add(Queue,sop-rb);add(Run,eop-sop);add(Tail,done-eop);
                const auto bin=slot.level==14?High:slot.level==11?Normal:
                               slot.level && slot.level<=7?Low:Fields;
                if(bin!=Fields){add(bin,1);add(bin+1,eop-sop);}
                __atomic_store_n(totals+End,done,__ATOMIC_RELAXED);
                __atomic_store_n(totals+Host,host,__ATOMIC_RELAXED);
                // Retain OPP 13 cost without mislabelling it as a 902 MHz job.
                observeCost(host,done,eop-sop,bin==Fields && slot.level!=13?0:slot.level);
            }
        }
        if(!valid){
#ifdef HES_CLICK_DETAIL
            clicks.retire(trace[ts&3],mach_absolute_time(),0,0,false);
#endif
            if(!ws)return;
            clearDemand();
        }
        __atomic_fetch_add(&seq,1u,__ATOMIC_RELEASE);
    }
    struct Snapshot { uint64_t value[Fields]; };
    bool read(Snapshot &s)const{
        for(unsigned retry=0;retry<3;retry++){
            const unsigned before=__atomic_load_n(&seq,__ATOMIC_ACQUIRE);
            if(before&1)continue;
            for(unsigned i=0;i<Fields;i++)s.value[i]=__atomic_load_n(totals+i,__ATOMIC_RELAXED);
            __atomic_thread_fence(__ATOMIC_ACQUIRE);
            if(before==__atomic_load_n(&seq,__ATOMIC_RELAXED))return true;
        }
        return false;
    }
    // The primary presenter owns these two fields. Timings stay in raw
    // firmware ticks until the decoder verifies the clock against the host.
    bool known=false;
    Snapshot base{};
    bool window(char *msg,unsigned size,unsigned a,unsigned b,unsigned frames){
        Snapshot cur;
        if(!read(cur)){known=false;return false;}
        const bool report=known && frames;
        auto old=base;
        base=cur;known=true;
        if(!report)return false;
        auto &v=cur.value;
        for(unsigned i=0;i<Fields;i++){
            if(v[i]<old.value[i])return false;
            v[i]-=old.value[i];
        }
        if(!v[Seen] || v[Seen]>65535 || v[Valid]>v[Seen])return false;
        const auto avg=[&](unsigned field,unsigned n){
            return v[n]?unsigned(v[field]/v[n]):0u;
        };
        uint64_t ns=0;
        absolutetime_to_nanoseconds(v[Host],&ns);
        const unsigned khz=old.value[Host] && ns>=500000000 && v[End]<1000000000000ull?
            unsigned(v[End]*1000000ull/ns):0;
        const int len=snprintf(msg,size,"MARK DPU RUN %x %x %x %x/%x %x/%x/%x %x/%x %x/%x %x/%x %x",
            a,b,frames,unsigned(v[Seen]),unsigned(v[Valid]),avg(Queue,Valid),avg(Run,Valid),
            avg(Tail,Valid),unsigned(v[Low]),avg(LowRun,Low),unsigned(v[Normal]),avg(NormalRun,Normal),
            unsigned(v[High]),avg(HighRun,High),khz);
        return len>0 && unsigned(len)<size;
    }
};
