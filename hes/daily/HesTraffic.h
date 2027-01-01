#pragma once
#include <stdint.h>

// en0 byte deltas over actual elapsed time. Never count a disconnect,
// a reset of the interface counters or a long sleep as a traffic interval.
struct HesTraffic {
    uint64_t at=0, rx=0, tx=0;
    unsigned down=0,up=0;
    static unsigned kbps(uint64_t n,uint64_t ms){
        if(n>UINT64_MAX/8 || !ms)return 0;
        const uint64_t value=n*8/ms;
        return value>UINT32_MAX?0:unsigned(value);
    }
    bool update(bool connected,uint64_t now,uint64_t in,uint64_t out){
        const uint64_t dt=now-at;
        const bool valid=connected && at && now>at && dt<=5000 && in>=rx && out>=tx;
        down=valid?kbps(in-rx,dt):0;
        up=valid?kbps(out-tx,dt):0;
        at=connected?now:0;
        rx=in;
        tx=out;
        return valid;
    }
};
