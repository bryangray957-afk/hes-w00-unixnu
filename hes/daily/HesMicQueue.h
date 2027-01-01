// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include "HesMicAbi.h"
#include "ShengAudioReach.h"

namespace hes::mic {
constexpr uint32_t port=0x2002u,tag=0x80000000u;
constexpr uint32_t bytes=HesMicPeriod*sizeof(int16_t);
constexpr uint64_t pa=0xafd10000ULL;
static_assert(bytes*HesMicSlots<=65536 && HesMicDepth<HesMicSlots && !(bytes&63));
static inline bool isCapture(const ArAnswer &a) {
    return a.dst_port==port || (a.dst_port==AR_PRM_IID && (a.token&tag));
}
struct Reads {
    struct Entry {uint32_t token,offset,count;};
    Entry entries[HesMicSlots];
    uint32_t head,used;
    uint32_t tail()const {return (head+used)%HesMicSlots;}
    bool submit(uint32_t id) {
        if(!(id&tag) || used>=HesMicDepth)return false;
        for(auto &p:entries)if(p.token==id)return false;
        entries[tail()]={id,0,0};
        ++used;
        return true;
    }
    // Unrelated and retired completions are ignored. A matching ticket
    // must match *all* DMA fields, even after a stop/start at the same PA.
    int claim(const ArAnswer &a,uint64_t dsp,uint32_t handle) {
        if(a.kind!=ArReadDone || a.opcode!=AR_OP_READ_DONE ||
           a.src_domain!=GPR_DOMAIN_ADSP || a.dst_domain!=GPR_DOMAIN_APPS ||
           a.src_port!=AR_IID_CAP_SHMEM || a.dst_port!=port || !(a.token&tag))return 0;
        for(unsigned i=0;i<used;i++){
            uint32_t pos=(head+i)%HesMicSlots;
            Entry &p=entries[pos];
            if(p.token!=a.token || p.count)continue;
            if(a.status || !handle || a.handle!=handle || a.address!=dsp+pos*bytes ||
               !a.data_bytes || a.offset>=bytes || a.data_bytes>bytes-a.offset ||
               ((a.offset|a.data_bytes)&1))return -1;
            p.offset=a.offset;
            p.count=a.data_bytes/2;
            return 1;
        }
        return 0;
    }
    bool pop(uint32_t &offset,uint32_t &frames) {
        auto &p=entries[head];
        if(!used || !p.count)return false;
        offset=head*bytes+p.offset;
        frames=p.count;
        p={};head=(head+1u)%HesMicSlots;--used;
        return true;
    }
};
}
