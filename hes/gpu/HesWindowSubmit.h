// SPDX-License-Identifier: MIT
#pragma once
#include <stdint.h>

// Only WindowServer's main thread accesses this state. Each external
// update owns one submission boundary. A second begin without a finish
// disables offload until the nesting unwinds.
struct HesWindowSubmit {
    unsigned depth=0;
    bool active=false;
    uint64_t start=0;
    void begin(uint64_t now,bool hardware) {
        if(depth!=UINT32_MAX)++depth;
        active=depth==1 && hardware;
        start=now;
    }
    void close(){
        active=false;
        if(depth && depth!=UINT32_MAX)--depth;
    }
    bool inside(uint64_t now) const {
        return depth==1 && active && now>=start && now-start<150000000ull;
    }
    static bool candidate(bool capture,bool present,bool waits,bool signals,
                          bool shadow,bool segmented,bool scheduled,bool error){
        return !(capture || present || waits || signals || shadow || segmented ||
                 scheduled || error);
    }
};
