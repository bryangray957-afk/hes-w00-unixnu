// SPDX-License-Identifier: MIT
#pragma once
#include <stdint.h>

// nextWakeupTime is a request, not a promise that an update will be sent.
// The main display's window thread keeps only the first and last requests
// between completed hardware updates. 511 denotes an absent/out-of-range time.
struct HesCaWake {
    uint64_t first=0,firstDue=0,last=0,lastDue=0;
    unsigned count=0;
    void ask(uint64_t now,double grid){
        const uint64_t due=grid>0 && grid<1.8e10 ? uint64_t(grid*1.e9) : 0;
        if(!count){first=now;firstDue=due;}
        last=now;lastDue=due;
        if(count<511)++count;
    }
    void write(uint64_t prior,uint64_t begin,uint16_t *p) const {
        const bool window=prior && first>=prior && first<=last && last<=begin && count;
        auto offset=[&](uint64_t t)->uint16_t{
            if(!window || !t)return 511;
            if(t<=prior)return 0;
            const auto ticks=(t-prior)/250000;
            return ticks<511?uint16_t(ticks):511;
        };
        p[0]=offset(first);p[1]=offset(firstDue);
        p[2]=offset(last);p[3]=offset(lastDue);
        p[4]=window?uint16_t(count):0;
    }
};
