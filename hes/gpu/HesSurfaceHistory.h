#pragma once
#include <stdint.h>

// The native job table drops retired targets. Keep the last successful
// submission on each ring for a bounded set of backing stores. Both sides
// run under the existing Adreno submit lock. No descriptor is retained.
struct HesDraw {
    // No packet contents, GPU addresses or handles. All fields are from
    // the submit manifest or explicit registers before the first draw.
    uint32_t status,words,draws,blits,groups,mask;
    uint32_t info,pitch,tl,br,screen,viewport,rb,sp,factors,psWords;
};
struct HesSurfaceStamp {
    uint32_t id,issued[2],uncertain;
    unsigned ring;
    HesDraw draw;
};
struct HesSurfaceHistory {
    struct Entry {
        uint64_t first,mid,last,bytes;
        HesSurfaceStamp stamp;
        uint32_t age,seen;
    };
    Entry entries[64];
    uint32_t next,clock,unknown,epoch,observations,frame,budget;

    void reset(uint32_t recovery){
        for(auto &e:entries)e={};
        clock=unknown=observations=frame=budget=0;
        epoch=recovery;
        // Never relabel an eviction or a reset with the previous ID.
    }
    Entry &get(uint64_t first,uint64_t mid,uint64_t last,uint64_t bytes){
        Entry *oldest=nullptr;
        for(auto &e:entries){
            if(!e.stamp.id){oldest=&e;break;}
            if(e.first==first && e.mid==mid && e.last==last && e.bytes==bytes){
                e.age=++clock;
                return e;
            }
            // A busy desktop can write many offscreen textures in a frame.
            // Reserve at most the last 16 queried bindings across that churn.
            if(e.seen && observations-e.seen<16)continue;
            if(!oldest || int32_t(e.age-oldest->age)<0)oldest=&e;
        }
        if(!++next)++next;
        if(!oldest)oldest=&entries[0];
        *oldest={first,mid,last,bytes,{next,{0,0},unknown,0,{}},++clock,0};
        return *oldest;
    }
    void arm(uint32_t window){
        // Rechecks of the same copy must not replenish the budget.
        if(frame!=window){frame=window;budget=window?4u:0u;}
    }
    template<class Target>
    bool trace(const Target *writes,unsigned count){
        if(!budget)return false;
        for(unsigned k=0;k<count;++k){
            const auto &w=writes[k];
            if(w.byte_len!=1440ull*2304*8 && w.byte_len!=1440ull*2304*4)continue;
            for(const auto &e:entries){
                if(e.seen && observations-e.seen<16 && e.first==w.first_pa && e.mid==w.mid_pa &&
                   e.last==w.last_pa && e.bytes==w.byte_len){
                    --budget;
                    return true;
                }
            }
        }
        return false;
    }
    template<class Target>
    void record(const Target *writes,unsigned count,bool complete,unsigned ring,
                uint32_t fence,uint32_t recovery,HesDraw draw={}){
        if(epoch!=recovery)reset(recovery);
        if(!complete || ring>=2 || !fence){
            ++unknown;
            return;
        }
        for(unsigned k=0;k<count;++k){
            const auto &w=writes[k];
            if(!w.first_pa || !w.mid_pa || !w.last_pa || !w.byte_len){++unknown;continue;}
            auto &s=get(w.first_pa,w.mid_pa,w.last_pa,w.byte_len).stamp;
            s.issued[ring]=fence;
            s.uncertain=unknown;
            s.ring=ring;
            s.draw=draw;
        }
    }
    HesSurfaceStamp read(uint64_t first,uint64_t mid,uint64_t last,uint64_t bytes,uint32_t recovery){
        if(epoch!=recovery)reset(recovery);
        if(!first || !mid || !last || !bytes)return {};
        auto &entry=get(first,mid,last,bytes);
        entry.seen=++observations;
        auto s=entry.stamp;
        s.uncertain=unknown-s.uncertain;
        return s;
    }
};
extern HesSurfaceHistory hesSurfaceHistory;
