// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include "HesDpaAbi.h"
#include "HesDpaGraph.h"
#include <string.h>

namespace hes::dpa {
constexpr unsigned bytes=HesDpaPeriod*4,depth=4,slots=16;
constexpr unsigned window=32768;
static_assert(slots*bytes<=window && bytes%64==0 && depth<slots);
struct Queue {
    uint64_t head;
    uint32_t next,tickets[slots],queued;
    void reset(){
        head=0;queued=0;
        // Keep the serial distinct across sessions and map-handle reuse.
        memset(tickets,0,sizeof tickets);
    }
    uint32_t issue(){
        if(queued>=depth)return 0;
        for(unsigned n=0;n<slots;n++){
            if(!++next)++next;
            auto &slot=tickets[next%slots];
            if(!slot){slot=next;++queued;return slot;}
        }
        return 0;
    }
    int done(const ArAnswer &r,uint64_t address,uint32_t handle){
        if(!r.token || !queued || tickets[r.token%slots]!=r.token ||
           r.kind!=ArWriteDone || r.opcode!=AR_OP_WRITE_DONE ||
           r.src_port!=HesDpaShmem || r.dst_port!=HesDpaPort ||
           r.src_domain!=GPR_DOMAIN_ADSP || r.dst_domain!=GPR_DOMAIN_APPS)return 0;
        if(r.status || !handle || r.handle!=handle ||
           r.address!=address+(r.token%slots)*bytes)return -1;
        tickets[r.token%slots]=0;
        --queued;return 1;
    }
    // The consumer owns its own index. No count in user memory determines a
    // DMA address or submission length. Underflow never repeats old audio.
    int read(HesDpaRing *r,int16_t *out){
        const auto tail=__atomic_load_n(&r->produced,__ATOMIC_ACQUIRE);
        if(tail<head || tail-head>HesDpaFrames)return -1;
        unsigned count=unsigned(tail-head);
        if(count>HesDpaMax){
            head=tail-HesDpaPeriod*depth;
            count=HesDpaPeriod*depth;
        }
        if(count>HesDpaPeriod)count=HesDpaPeriod;
        unsigned first=HesDpaFrames-unsigned(head%HesDpaFrames);
        if(first>count)first=count;
        memcpy(out,r->pcm[head%HesDpaFrames],first*4);
        if(first<count)memcpy(out+2*first,r->pcm[0],(count-first)*4);
        if(count<HesDpaPeriod)memset(out+2*count,0,(HesDpaPeriod-count)*4);
        head+=count;
        __atomic_store_n(&r->consumed,head,__ATOMIC_RELEASE);
        return int(count);
    }
};
}
