// Passive observations on the serialized display path, never the USB worker.
#pragma once
#include <stdint.h>
#include "HesPanelTiming.h"

namespace hesdpu {
// Adapt Baldur's shorter latch waits near a measured boundary to a command
// panel without a reliable line counter. Bracket TE changes in Mach time.
// Only the DELTA of the 19.2 MHz stamp is meaningful in that clock domain.
// A prediction never confirms a flip or releases a surface.
struct LatchPace {
    uint64_t last=0,lo=0,hi=0;
    unsigned stamp=0;
    void observe(unsigned value,uint64_t begin,uint64_t end,unsigned hz=120){
        if(value==~0u || end<begin || begin<last || end-begin>200000ull){
            *this={};return;
        }
        if(last && stamp!=value){
            const unsigned dt=value-stamp;
            const unsigned unit=timing::ticks(hz);
            const unsigned steps=dt<5u*unit ? (dt+unit/2)/unit : 0;
            if(timing::matches(dt,hz,steps) &&
               end-last<=36000000ull){
                // For a submission gap, transport the earlier bracket by
                // the measured interval, then intersect with this sample.
                uint64_t a=last,b=end;
                if(hi && end>=hi && end-hi<=36000000ull && end<UINT64_MAX-40000000ull){
                    const uint64_t ns=uint64_t(dt)*625/12;
                    const uint64_t lower=lo+ns-30000,upper=hi+ns+30000;
                    if(lower>a)a=lower;
                    if(upper<b)b=upper;
                    if(a>b){a=last;b=end;}
                }
                if(b-a<=1800000ull){lo=a;hi=b;}
                else lo=hi=0;
            }else lo=hi=0;
        }else if(!last || (hi && (end<hi || end-hi>timing::period(hz)+266667ull)))lo=hi=0;
        last=begin;stamp=value;
    }
    bool justAdvanced(unsigned from,uint64_t issued,uint64_t now,unsigned hz)const{
        return last && last>=issued && now>=last && now-last<=250000 &&
               from!=~0u && stamp!=~0u && timing::matches(stamp-from,hz);
    }
    unsigned delay(uint64_t now,bool sameEdge,unsigned credits,unsigned hz=120)const{
        const uint64_t period=timing::period(hz);
        if(!hi || now<hi || now<last || now-last>250000 || now-hi>period+266667ull ||
           now-lo>period+366667ull || !credits)return 1000;
        const uint64_t age=now-lo;
        // A command-mode CTL can keep its flush bit set until TE itself.
        // Coalesce intermediate callbacks only for the armed TE bracket.
        // Stay 100 us early relative to the *oldest* estimate, never delay
        // a lagging counter after TE and never manufacture completion.
        if(sameEdge && timing::active(hz)){
            if(age+280000ull>=period)return 180;
            const uint64_t us=(period-age-100000ull)/1000;
            return us<3800?unsigned(us):3800;
        }
        if(age+1183333ull<period)return 1000;
        if(age+583333ull<period)return unsigned((period-183333ull-age)/1000ull);
        return 400;
    }
};
// The deadline requested from IOTimerEventSource is relative. Measure
// delivery on the same serialized path, including time to acquire the gate.
// Only compensate a known upcoming TE. Never learn a stalled workloop.
struct TimerSlip {
    uint64_t expected=0;
    unsigned samples=0, average=0, adjusted=0, stalled=0;
    void observe(uint64_t now){
        const auto due=expected;
        expected=0;
        if(!due || now<due)return;
        const auto delay=now-due;
        if(delay>2000000ull){++stalled;return;}
        const unsigned us=unsigned(delay/1000);
        average=samples?(average*7+us+4)/8:us;
        ++samples;
    }
    unsigned arm(uint64_t now,unsigned us,bool predicted){
        // Keep the fallback tick, distant coalesced wake, post-TE retries
        // and minimum interval unchanged. Do not grant extra fast polls.
        if(predicted && samples>=3 && us>300 && us<3800 && us!=1000 && average>20){
            const unsigned delta=average<350?average:350;
            us-=delta<us-180?delta:us-180;
            ++adjusted;
        }
        expected=(UINT64_MAX-now>=uint64_t(us)*1000)?now+uint64_t(us)*1000:0;
        return us;
    }
};
struct Cadence {
    uint64_t priorStart = 0, lastReport = 0, waiting = 0;
    unsigned stamp = 0, shortTE = 0, longTE = 0, otherTE = 0, slow = 0;
    bool fresh = false, observing = false;

    // A 320000 tick jump can be two 120 Hz intervals. Require every
    // observation between both edges to be less than 6 ms apart. Include
    // the MMIO read and any intervening preemption in that bound.
    void observe(unsigned current, uint64_t startNs, uint64_t endNs,unsigned hz=120) {
        const unsigned gap=hz>165?unsigned(timing::period(hz)*3/4):hz==165?4500000u:6000000u;
        if (current == ~0u || endNs < startNs || endNs - startNs >= gap) {
            observing = fresh = false;
            return;
        }
        if (!observing || startNs < priorStart || endNs - priorStart >= gap) {
            fresh = false;
        } else if (stamp != current) {
            const unsigned dt = current - stamp; // TE low word wraps at ~224 s
            if (fresh) {
                if (timing::matches(dt,hz)) ++shortTE;
                else if (dt >= 313600 && dt <= 326400) ++longTE;
                else ++otherTE;
            }
            fresh = true;
        }
        observing = true;
        priorStart = startNs;
        stamp = current;
    }

    bool latch(uint64_t nowNs, uint64_t delayNs,unsigned hz=120) {
        waiting += delayNs;
        slow += delayNs >= 2*timing::period(hz)+1;
        if (lastReport && nowNs >= lastReport && nowNs - lastReport < 4000000000ull)
            return false;
        lastReport = nowNs;
        return true;
    }
};
}
