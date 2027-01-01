// One owner, the primary display work loop. Keep the real swap head in
// the family queue. Never retain a pointer or signal a synthetic latch.
#pragma once
#include <stdint.h>
struct HesBlankPace {
    // Eight validated slots at 350 ms plus the 12 ms key period fit
    // inside the family's 5 second cancellation window.
    static constexpr uint64_t intervalMs=350;
    uint64_t sequence=0,last=0;
    bool hidden=false,held=false;
    bool due(uint64_t now) const {
        return !sequence || now<last || now-last>=intervalMs;
    }
    bool defer(uint64_t id,uint64_t now){
        if(!hidden || !id)return false;
        // A producer/lease retry for the same head may proceed immediately.
        if(sequence==id)return false;
        if(!due(now)){held=true;return true;}
        sequence=id;last=now;held=false;
        return false;
    }
    bool tick(bool blank,uint64_t now){
        const bool kick=held && (!blank || due(now));
        if(!blank){*this={};return kick;}
        hidden=true;
        if(kick)held=false;
        return kick;
    }
};
