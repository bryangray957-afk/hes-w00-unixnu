// SPDX-License-Identifier: MIT
#pragma once
#include <stddef.h>
#include <stdint.h>

// The caller owns the pool lock and does all retirement, descriptor and
// first-use checks. Selection never changes the entry.
struct HesTextureChoice {
    uint64_t bytes;
    bool selected=false, exact=false;
    unsigned rank=~0u;
    uint64_t best=~uint64_t(0);
    explicit HesTextureChoice(uint64_t n):bytes(n){}
    template<class Entry> static bool unmapped(const Entry &e){
        return e.noCpuMap && !e.res.cpu_ptr && e.res.token_id && e.epoch &&
            e.allocBytes && e.allocBytes==e.res.size_bytes;
    }
    // GPU-only pool. Match NativeMetal's best-fit order. Reuse a different
    // layout only on a strictly smaller fit or when no same-layout BO fits.
    // A descriptor match may already have slack from the first allocation.
    bool consider(uint64_t size,bool sameLayout,bool sameDescriptor){
        if(!bytes || size<bytes)return false;
        const uint64_t slack=size-bytes;
        if(slack>bytes || slack>(8ULL<<20))return false;
        const unsigned score=sameLayout?(sameDescriptor?0u:1u):2u;
        if(selected && (size>best || (size==best && score>=rank)))return false;
        selected=true;
        best=size;
        rank=score;
        exact=score==0;
        return true;
    }
    bool optimal() const {return exact && best==bytes;}

    // Soft limits for retired WS textures only. No up-front allocation.
    // Leave space for two bursts of three ~26 MiB targets and their
    // intermediates without displacing the much smaller CPU views.
    static constexpr uint64_t capacity=256ull<<20;
    static constexpr size_t entries=160;
    static constexpr uint64_t large=4ull<<20, minSmall=256ull<<10;
    static constexpr uint64_t keep=176ull<<20, keepViews=48ull<<20;
    static constexpr uint64_t keepSmall=8ull<<20, keepSmallViews=16ull<<20;
    // A burst of tiny mapped objects must not consume all 160 slots.
    static constexpr uint64_t keepTinyViews=4ull<<20;
    static constexpr size_t tinySlots=24;
    static_assert(keep+keepViews+keepSmall+keepSmallViews+keepTinyViews<capacity,"no space for transient textures");
    static constexpr uint64_t holdNs=24000000000ull;
    enum Class { Short, Target, View, SmallTarget, SmallView, TinyView };
    template<class Entry> static Class group(const Entry &e){
        if(!e.res.token_id || !e.epoch || e.sampleCount!=1 ||
           e.allocBytes!=e.res.size_bytes || e.allocBytes<4096)return Short;
        if(e.allocBytes<minSmall)
            return !e.noCpuMap && e.res.cpu_ptr ? TinyView : Short;
        if(e.noCpuMap && !e.res.cpu_ptr && e.allocBytes<=(32ull<<20))
            return e.allocBytes<large ? SmallTarget : Target;
        if(!e.noCpuMap && e.res.cpu_ptr && e.allocBytes<=(24ull<<20))
            return e.allocBytes<large ? SmallView : View;
        return Short;
    }
    struct Remaining {
        uint64_t targets=0,views=0,small=0,smallViews=0,tiny=0;
        size_t tinyCount=0;
        template<class Entry> void include(const Entry &e){
            switch(group(e)){
                case Target: targets+=e.allocBytes; break;
                case View: views+=e.allocBytes; break;
                case SmallTarget: small+=e.allocBytes; break;
                case SmallView: smallViews+=e.allocBytes; break;
                case TinyView: tiny+=e.allocBytes; ++tinyCount; break;
                default: break;
            }
        }
        template<class Pool> Remaining(const Pool &p,bool desktop){
            if(desktop)for(const auto &e:p)include(e);
        }
        template<class Entry> bool retain(const Entry &e){
            const auto c=group(e);
            if(c==Short)return false;
            if(c==TinyView){
                if(!tinyCount || tiny<e.allocBytes)return false;
                const bool protect=tinyCount<=tinySlots && tiny<=keepTinyViews;
                --tinyCount;
                tiny-=e.allocBytes;
                return protect;
            }
            auto &remaining=c==Target?targets:c==View?views:c==SmallTarget?small:smallViews;
            if(remaining<e.allocBytes)return false;
            const bool protect=remaining<=(c==Target?keep:c==View?keepViews:
                                           c==SmallTarget?keepSmall:keepSmallViews);
            remaining-=e.allocBytes;
            return protect;
        }
    };
    // The caller holds the pool lock. bytes includes any detached fill
    // reservation, slots excludes it. Account for the incoming entry before
    // classifying victims. Plan all removals first, then compact once in
    // arrival order. If the new entry cannot fit, leave the pool intact.
    template<class Pool,class Entry,class Retired>
    static bool makeRoom(Pool &p,uint64_t &bytes,const Entry &incoming,
                         size_t slots,uint64_t limit,Retired &out,uint64_t reserved=0){
        if(reserved>bytes || reserved>limit || !slots || p.size()>entries || !incoming.allocBytes || incoming.allocBytes>limit)
            return false;
        const auto spare=limit-incoming.allocBytes;
        if(reserved>spare)return false;
        if(p.size()<slots && bytes<=spare)return true;
        Remaining remaining(p,true);
        remaining.include(incoming);
        // ReadyTexture can only detach a mapped, single-sample view. Its
        // charge stays in bytes; count it once against the View quota too.
        remaining.views+=reserved;
        bool drop[entries]={};
        uint64_t kept=bytes;
        size_t count=p.size();
        for(size_t i=0;i<p.size() && (count>=slots || kept>spare);++i){
            if(remaining.retain(p[i]))continue;
            if(kept<p[i].allocBytes)return false;
            kept-=p[i].allocBytes;
            drop[i]=true;
            --count;
        }
        if(count>=slots || kept>spare || kept<reserved)return false;
        size_t dst=0;
        for(size_t i=0;i<p.size();++i){
            if(drop[i])out.push_back(p[i].res);
            else{
                if(dst!=i)p[dst]=p[i];
                ++dst;
            }
        }
        while(p.size()>dst)p.pop_back();
        bytes=kept;
        return true;
    }
};
