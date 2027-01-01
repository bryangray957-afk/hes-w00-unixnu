#pragma once
#include "../gpu/HesSurfaceHistory.h"
#include "HesSourceSample.h"

// Owned by the serialized primary presenter. A retry must not resnapshot
// unrelated queues. A producer can, however, submit a NEW surface writer.
extern "C" unsigned hes_present_counts[7];
struct HesPendingFrame {
    const void *head;
    uint64_t global,required;
    uint32_t initial[3],epoch,attempts,flags;
    enum : unsigned {
        Busy=1, Unknown=2, Writer=4, Late=8, DuringCopy=16, Fallback=32,
        Waited=64, Recheck=128, DuringSync=256, FinalRetry=512
    };
};

template<class Info> struct HesSurfaceRead {
    Info info;
    HesSurfaceStamp stamp;
    uint64_t generation;
    uint32_t software;
    bool known;

    bool blocked() const {return !known && info.detail_state!=0;}
    // Only the final check of a full, private FP16 conversion. A busy
    // publication lock alone carries no new evidence about the writer.
    // Yield once per head, with neither the memory prepare nor GPU lock held.
    template<class Yield,class Query>
    void retryFinal(HesPendingFrame &attempt,Yield yield,Query query){
        if(known || info.detail_state!=1 || (attempt.flags&HesPendingFrame::FinalRetry))return;
        attempt.flags|=HesPendingFrame::FinalRetry;
        yield();
        *this=query();
    }
    uint64_t pending(uint64_t initial,uint64_t required=0) const {
        if(!known)return required?required:initial;
        uint64_t pair=0;
        for(unsigned r=0;r<2;r++){
            const uint32_t done=info.ring_done[r];
            uint32_t value=0;
            auto consider=[&](uint32_t t){
                if(t && int32_t(t-done)>0 && (!value || int32_t(t-value)>0))value=t;
            };
            // An incomplete manifest can still identify a later possible
            // writer. Keep both that target and the original fallback.
            if((info.flags&1) || !stamp.id)consider(uint32_t(initial>>(32*r)));
            consider(uint32_t(required>>(32*r)));
            if(info.flags&(2u<<r))consider(info.surf_target[r]);
            consider(stamp.issued[r]);
            pair|=uint64_t(value)<<(32*r);
        }
        return pair;
    }
    bool unchanged(const HesSurfaceRead &after) const {
        if(after.blocked() || known!=after.known || after.pending(0))return false;
        if(!known)return true; // not published at either snapshot
        if(info.recovery_epoch!=after.info.recovery_epoch)return false;
        if(!stamp.id)return !after.stamp.id && info.global_submitted==after.info.global_submitted;
        // generation's high word also changes for unrelated evictions.
        return stamp.id==after.stamp.id && stamp.uncertain==after.stamp.uncertain &&
               stamp.issued[0]==after.stamp.issued[0] && stamp.issued[1]==after.stamp.issued[1] &&
               uint32_t(generation)==uint32_t(after.generation);
    }
};
