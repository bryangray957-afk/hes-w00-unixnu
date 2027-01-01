// HD224 command-mode INTF1. The existing panel switch is a prerequisite.
// The .117 sde_hw_intf_{setup,get}_autorefresh_config routines use bit 31
// and the low 16 bits at +0x2b4. Never disable the inherited refresh engine.
#pragma once
#include <stdint.h>
#include "HesPanelTiming.h"

namespace hesdpu {
namespace refresh {
constexpr unsigned inherited=0x80000002u, single=0x80000001u;
enum Result : unsigned { Skipped, AlreadySingle, Confirmed, Unchanged, Restored, Uncertain };

template<class Bus>
bool matches(Bus &bus,unsigned value){
    return bus.owned() && bus.config()==value;
}

// Check changes in both frame counters over 12 adjacent TE periods.
// Require TE at the two sample boundaries to bracket both register reads.
// One edge of phase uncertainty at either end is acceptable.
template<class Bus>
bool observe(Bus &bus,unsigned config,unsigned phase,unsigned hz=120){
    if(!matches(bus,config))return false;
    const unsigned initial=bus.te();
    if(initial==~0u)return false;
    unsigned prior=initial,edges=0,firstA=0,firstB=0;
    const uint64_t start=bus.ns();
    for(unsigned i=0;i<180;i++){
        bus.delay();
        const uint64_t now=bus.ns();
        if(now<start || now-start>180000000ull)return false;
        const unsigned stamp=bus.te();
        if(stamp==~0u)return false;
        if(stamp==prior)continue;
        const unsigned delta=stamp-prior;
        if(!timing::matches(delta,hz))return false;
        prior=stamp;
        if(++edges!=1 && edges!=13)continue;
        const auto a=bus.ac(),b=bus.a4();
        if(a==~0u || b==~0u || stamp!=bus.te())return false;
        if(edges==1){firstA=a;firstB=b;continue;}
        const unsigned da=a-firstA,db=b-firstB;
        bus.record("AUTOCOUNT",phase,da,db);
        const unsigned expected=config==inherited?6:12;
        return da>=expected-1 && da<=expected+1 && db>=expected-1 && db<=expected+1 &&
               matches(bus,config);
    }
    return false;
}

template<class Bus>
Result probe(Bus &bus,unsigned hz){
    if(!timing::active(hz) || !bus.owned())return Skipped;
    if(bus.config()==single){
        if(hz==165)return observe(bus,single,1,hz) && observe(bus,single,2,hz)?Confirmed:Uncertain;
        return AlreadySingle;
    }
    if(!observe(bus,inherited,0,hz) || !matches(bus,inherited))return Skipped;
    bus.set(single);
    if(observe(bus,single,1,hz) && observe(bus,single,2,hz))return Confirmed;
    // Do not overwrite a foreign configuration. Only restore our own change
    // while the boot buffer, both pipes and the controller are still ours.
    if(matches(bus,inherited))return Unchanged;
    if(!matches(bus,single))return Uncertain;
    bus.set(inherited);
    return matches(bus,inherited) && observe(bus,inherited,3,hz)?Restored:Uncertain;
}
}
}
