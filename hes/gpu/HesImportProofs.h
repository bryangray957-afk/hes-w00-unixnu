// SPDX-License-Identifier: MIT
#pragma once
#include <stdint.h>
#include <stddef.h>

// One VM audit owns the mapping pointers. They are never retained across a
// lock drop, a call into the publisher or a retry.
template<class Mapping>
struct HesAuditMappings {
    const Mapping *slots[32]{};
    template<class Find>
    const Mapping *get(uint64_t handle,Find find){
        auto &slot=slots[(handle^(handle>>32))&31];
        if(slot && slot->handle==handle)return slot;
        return slot=find(handle);
    }
};

// The only answer cached across jobs is that these exact physical ranges
// were disjoint in the import index. No mapping, surface or lease pointers.
// Invalidate under g.lock for every map/unmap in every VM and index release.
// A live imported VM mapping owns its wired span list until unmap. A
// successful lookup of (root + ASID, non-reused handle) within that epoch
// therefore also identifies large scatter lists. No raw pointers survive.
// Without an immutable VM identity, compare all physical ranges as before.
// A hit consumes the original budget and never proves CPU ownership.
struct HesImportProofs {
    static constexpr unsigned Slots=32, MaxSpans=64;
    struct Range { uint64_t physical,bytes; };
    struct Proof {
        uint64_t epoch,bytes;
        unsigned count;
        Range ranges[MaxSpans];
    };
    Proof proofs[Slots]{};
    struct Identity {
        uint64_t epoch,root,handle,bytes,spans;
    };
    static constexpr unsigned LiveSlots=128;
    Identity live[LiveSlots]{};
    uint64_t identityHits=0;
    uint64_t epoch=1;
    uint64_t hits=0,walks=0,saved=0;

    void invalidate(){
        if(!++epoch){
            for(auto &p:proofs)p.epoch=0;
            for(auto &p:live)p.epoch=0;
            epoch=1;
        }
    }

    template<class Memory,class Index,class Audit>
    bool check(const Memory &m,const Index &index,unsigned &remaining,Audit &audit,
               uint64_t root=0,uint64_t handle=0){
        const uint64_t bytes=m.bytes();
        const auto *ranges=m.spans();
        const size_t count=m.spanCount();
        if(!m.imported() || !bytes || (bytes&4095) || (bytes>>12)>remaining ||
           !ranges || !count || index.degraded())return false;
        // Only the locked NativeAdrenoVm resolver supplies these IDs.
        // A physical root can be reused after teardown, so an import
        // epoch and the complete handle are mandatory, even for ASID hits.
        Identity *key=nullptr;
        if(root && (root>>48) && !(root&4095) && (root&0xfffffffff000ULL) &&
           handle && index.liveImports() && index.hasPartialAlias()){
            key=&live[((handle^(root>>12)^(root>>48))*0x9e3779b97f4a7c15ULL)>>(64-7)];
            if(key->epoch==epoch && key->root==root && key->handle==handle &&
               key->bytes==bytes && key->spans==count){
                remaining-=unsigned(bytes>>12);
                saved+=bytes>>12;
                ++hits;
                ++identityHits;
                return true;
            }
        }
        Proof *proof=nullptr;
        if(count<=MaxSpans && index.liveImports() && index.hasPartialAlias()){
            const uint64_t page=ranges[0].physical>>12;
            proof=&proofs[((page^(bytes>>12))*0x9e3779b97f4a7c15ULL)>>(64-5)];
            if(proof->epoch==epoch && proof->bytes==bytes && proof->count==count){
                size_t i=0;
                for(;i<count;++i)
                    if(ranges[i].physical!=proof->ranges[i].physical ||
                       ranges[i].bytes!=proof->ranges[i].bytes)break;
                if(i==count){
                    remaining-=unsigned(bytes>>12);
                    saved+=bytes>>12;
                    ++hits;
                    if(key)*key={epoch,root,handle,bytes,count};
                    return true;
                }
            }
        }
        ++walks;
        if(!audit.unmixed(m,index,remaining))return false;
        if(key)*key={epoch,root,handle,bytes,count};
        if(proof){
            for(size_t i=0;i<count;++i)proof->ranges[i]={ranges[i].physical,ranges[i].bytes};
            proof->count=unsigned(count);
            proof->bytes=bytes;
            proof->epoch=epoch;
        }
        return true;
    }
};
