#pragma once
#include <stdint.h>
namespace hesufs {
// The two HES latency groups both request 44 us. XNU's WFE recommendation
// is a hint, not a hard bound on scheduling or interrupt latency.
struct CanoeLatency {
    static constexpr unsigned voteUs=44;
    uint64_t hint=0;
    unsigned stats[7]{};
    enum { windows, shortChecks, deadlines, backoffs, irqSleeps, missed, active };
#ifdef HES_CQ_WAIT
    // E1 measures just the 1/4 us CQ pauses. Both workers contribute to
    // the elapsed total, including time descheduled within each pause.
    static_assert(HES_CQ_WAIT>=1 && HES_CQ_WAIT<=3);
    unsigned hz=0,timed=0,requested=0,longPauses=0,fallbacks=0;
    uint64_t ticks=0;
    template<class Clock,class Delay> void pause(unsigned us,Clock clock,Delay delay,bool fast=false){
        if(us!=1 && us!=4){delay(us);return;}
        const unsigned rate=__atomic_load_n(&hz,__ATOMIC_ACQUIRE);
        if(!rate){delay(us);return;}
        const uint64_t begin=clock();
        uint64_t end=begin;
        bool done=false;
        // Keep interrupts and preemption enabled. Use the raw counter only
        // on the verified HES timebase. Bound reads even if the timer stalls.
        const bool direct=HES_CQ_WAIT==2 || (HES_CQ_WAIT==3 && fast);
        if(direct && rate==19200000){
            const unsigned target=(us*192+9)/10;
            for(unsigned i=0;i<512;i++){
                end=clock();
                if(end<begin)break;
                if(end-begin>=target){done=true;break;}
            }
        }
        if(!done){
            if(direct)__atomic_add_fetch(&fallbacks,1u,__ATOMIC_RELAXED);
            delay(us);
            end=clock();
        }
        if(end<begin)return;
        const uint64_t elapsed=end-begin;
        __atomic_add_fetch(&ticks,elapsed,__ATOMIC_RELAXED);
        __atomic_add_fetch(&requested,us,__ATOMIC_RELAXED);
        if(elapsed>=(uint64_t(rate)*voteUs+999999)/1000000)
            __atomic_add_fetch(&longPauses,1u,__ATOMIC_RELAXED);
        __atomic_add_fetch(&timed,1u,__ATOMIC_RELAXED);
    }
    bool snapshot(uint32_t *out) const {
        const unsigned rate=__atomic_load_n(&hz,__ATOMIC_ACQUIRE);
        if(!rate)return false;
        out[0]=HES_CQ_WAIT;
        out[1]=rate;
        out[2]=__atomic_load_n(&timed,__ATOMIC_RELAXED);
        out[3]=__atomic_load_n(&requested,__ATOMIC_RELAXED);
        const uint64_t t=__atomic_load_n(&ticks,__ATOMIC_RELAXED);
        out[4]=unsigned((t/rate)*1000000+(t%rate)*1000000/rate);
        out[5]=__atomic_load_n(&longPauses,__ATOMIC_RELAXED);
        out[6]=__atomic_load_n(&fallbacks,__ATOMIC_RELAXED);
        return true;
    }
#endif
    void count(unsigned i){__atomic_add_fetch(stats+i,1u,__ATOMIC_RELAXED);}
    void set(uint64_t &slot,bool on){
        __atomic_store_n(&slot,on?hint:0,__ATOMIC_RELEASE);
        __atomic_store_n(stats+active,on?voteUs:0u,__ATOMIC_RELEASE);
        if(on)count(windows);
    }
    // Under a deep queue (>= 6 in-flight commands) sleeping on the completion
    // interrupt from the first waiter check avoids burning CPU that other
    // cores need; low queue depth keeps the short checks (Sheng CompletionWait
    // ufsAdaptiveSpinTicks). Polled or interrupt-less waits cannot sleep.
    static constexpr unsigned spinBusy=6;
    // First check hot CQ entries. Unsignalled queues cannot rely on the
    // main CQ interrupt. Back off only on long stalls, keeping the original
    // 512-iteration fault bound. Each completion restarts the fast path.
    static unsigned delayUs(unsigned attempt,bool irq,unsigned busy=0){
        if(irq && busy>=spinBusy)return voteUs;
        if(attempt<4)return 1;
        if(!irq && attempt<32)return 4;
        if(attempt<64)return voteUs;
        return 1000;
    }
};
}
