#pragma once
#include <stdint.h>
#include <string.h>
#include "ShengAudioAbi.h"

// One producer (AudioReach worker). Match each completion against a
// distinct issued token. Host clock drift must not reuse a live DMA slot.
namespace hes::pcm {
constexpr unsigned frames=SHENG_AUDIO_PERIOD_FRAMES, ring=SHENG_AUDIO_RING_FRAMES;
constexpr unsigned muted=1u<<4; // ShengAudioPlugIn.c kShengAudioOutputMuted
constexpr unsigned warmup=4;
template<unsigned slots> struct Output {
    uint32_t serial{},pending[slots]{};
    bool priming[slots]{};
    uint64_t consumed{};
    void start(ShengAudioControl *c,uint64_t first){
        memset(pending,0,sizeof pending);
        consumed=first*frames;
        __atomic_store_n(&c->out_consumed,consumed,__ATOMIC_RELEASE);
    }
    uint32_t acquire(bool silent=false){
        for(unsigned i=0;i<slots;i++){
            if(!++serial)++serial; // ar_write rejects token zero
            if(!pending[serial%slots]){
                pending[serial%slots]=serial;
                priming[serial%slots]=silent;
                return serial;
            }
        }
        return 0;
    }
    bool complete(uint32_t token,bool *silent=nullptr){
        auto &active=pending[token%slots];
        if(!token || active!=token)return false;
        if(silent)*silent=priming[token%slots];
        active=0;
        return true;
    }
    // Corresponds to Sheng AudioProbe's shared timeline. No gain or
    // offset calculation depends on counters provided by userspace.
    void take(ShengAudioControl *c,int16_t *src,int16_t *dst,uint64_t period){
        uint64_t begin=period*frames;
        if(begin<consumed){memset(dst,0,frames*4);return;}
        // A forward drift correction skips slots. Clear skipped audio
        // before the next ring wrap so it cannot reappear later.
        if(begin>consumed){
            unsigned skipped=begin-consumed>ring?ring:unsigned(begin-consumed);
            unsigned at=unsigned(consumed%ring);
            unsigned head=skipped<ring-at?skipped:ring-at;
            memset(src+2*at,0,head*4);
            if(head<skipped)memset(src,0,(skipped-head)*4);
        }
        unsigned at=unsigned(begin%ring);
        unsigned head=frames<ring-at?frames:ring-at;
        memcpy(dst,src+2*at,head*4);
        memset(src+2*at,0,head*4);
        if(head<frames){
            memcpy(dst+2*head,src,(frames-head)*4);
            memset(src,0,(frames-head)*4);
        }
        consumed=begin+frames;
        __atomic_store_n(&c->out_consumed,consumed,__ATOMIC_RELEASE);
    }
};
}
