// SPDX-License-Identifier: MIT
#pragma once
#include <stdint.h>

// ArmCpu 3c8744f. Track one dominant device SPI per IRQ entry, even
// when other devices are interleaved. No allocations, calls or atomics
// on the ordinary path. Never classify an IPI, timer or LPI as a device.
struct HesIrqDrain {
    static constexpr unsigned threshold=16384, limit=200000;
    unsigned candidate=0,votes=0;
    bool observe(unsigned id){
        if(id<32 || id>=1004)return false;
        if(!votes)candidate=id;
        if(candidate!=id){--votes;return false;}
        if(++votes<threshold)return false;
        votes=0;
        return true;
    }
    // Check trigger mode and reassertion after EOI. An owner that already
    // masked its line (including UFS) is responsible for its own rearm.
    template<class Read,class Write>
    static bool contain(uintptr_t dist,unsigned id,Read read,Write write){
        if(!dist || id<32 || id>=1004)return false;
        const unsigned cfg=read(dist,0xc00+4*(id/16));
        if(cfg&(2u<<(2*(id%16))))return false;
        const unsigned word=4*(id/32), bit=1u<<(id%32);
        const unsigned enabled=read(dist,0x100+word);
        if(!(enabled&bit))return false;
        const unsigned pending=read(dist,0x200+word);
        if(pending==~0u || !(pending&bit))return false;
        write(dist,0x180+word,bit);
        return true;
    }
};
