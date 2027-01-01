// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <stdint.h>
#include "../../iceland/package/dp/iceland_dp_link.h"
namespace hesdp {
// A single receptacle cannot be connected to the debug laptop while
// feeding a DP sink. Keep the last verified scan and most recent error
// separately. Never store EDID, serial numbers, pixels or addresses.
struct History {
    unsigned seq=0,width=0,height=0,mhz=0,lanes=0,khz=0,frames=0,format=0,error=0;
    void attached(const iceland_dp_link &l){
        const auto &m=l.modes[l.chosen];
        seq=l.seq;width=m.hdisplay;height=m.vdisplay;mhz=m.vrefresh_mhz;
        lanes=l.lanes;khz=l.rate_khz;
        frames=format=error=0;
    }
    void latched(unsigned current,bool half){
        if(seq && seq==current){
            format|=half?2u:1u;
            if(frames!=~0u)++frames;
        }
    }
    void fail(unsigned code){if(code)error=code;}
    bool ready()const{return seq || error;}
};
}
