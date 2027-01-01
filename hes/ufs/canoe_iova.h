#pragma once
#include "tables.h"
#include "canoe_pool.h"
namespace hesufs {
// For the strict translation provider only. The provider lock covers map,
// completion and unmap. Never reuse a page after uncertain invalidation.
class CanoeIova {
    static constexpr size_t stride=CanoePool::width*4096;
    uint64_t start=0;
    unsigned capacity=0;
    unsigned counts[CanoePool::slots]{};
    uint64_t generation[CanoePool::slots]{};
    bool failed=false;
public:
    static constexpr size_t bytes=stride*CanoePool::staged,wideBytes=stride*CanoePool::slots;
    // Reusing a tag also reuses its IOVA. Retain this token with the request.
    struct Lease { uint64_t bus=0, generation=0; };
    enum Result { Unavailable, Mapped, Quarantined };
    bool attach(Tables &t,uint64_t first,size_t n,uint64_t mask){
        if(start || (n!=bytes && n!=wideBytes) || !t.extendWindow(first,n,mask))return false;
        start=first;capacity=unsigned(n/stride);return true;
    }
    template<class Ops> Result map(Ops &ops,unsigned tag,const CanoePool::Scatter &s,Lease &lease){
        lease={};
        if(failed || !start || tag>=capacity || counts[tag] || generation[tag]==~uint64_t(0) ||
           !s.count || s.count>CanoePool::width)return Unavailable;
        uint64_t addr=start+stride*tag;
        if(!ops.mapClientPages(addr,s))return Unavailable;
        counts[tag]=s.count;
        if(!ops.commit(addr,s.count*4096)){failed=true;return Quarantined;}
        lease={addr,++generation[tag]};return Mapped;
    }
#ifdef HES_ROOT_STAGE
    // One generation covers all consecutive slots. All followers stay
    // unavailable until the one corresponding completion has drained.
    template<class Ops> Result mapRoot(Ops &ops,unsigned tag,const uint64_t *pa,unsigned n,
                                       uint16_t *index,Lease &lease){
        lease={};
        if(failed || !start || tag>=capacity || !n || n>RootRead::maxPages || !pa ||
           generation[tag]==~uint64_t(0) || !index)return Unavailable;
        unsigned run=RootRead::units(n);
        if(run>capacity-tag)return Unavailable;
        for(unsigned i=0;i<run;++i)if(counts[tag+i])return Unavailable;
        uint64_t addr=start+stride*tag;
        if(!RootRead::inClient(addr,n) || !ops.mapRootPages(addr,pa,n,index))return Unavailable;
        counts[tag]=n;
        for(unsigned i=1;i<run;++i)counts[tag+i]=~0u;
        if(!ops.commit(addr,n*4096)){failed=true;return Quarantined;}
        lease={addr,++generation[tag]};return Mapped;
    }
#endif
    template<class Ops> bool release(Ops &ops,unsigned tag,const Lease &lease,bool completed,
                                     uint64_t *retired=nullptr){
        if(failed || !start || tag>=capacity || !counts[tag] ||
           lease.generation!=generation[tag] || lease.bus!=start+stride*tag)return false;
#ifdef HES_ROOT_STAGE
        if(counts[tag]>RootRead::maxPages)return false; // not a run head
        const unsigned run=RootRead::units(counts[tag]);
        if(run>capacity-tag)return false;
        for(unsigned i=1;i<run;++i)if(counts[tag+i]!=~0u)return false;
#else
        constexpr unsigned run=1;
#endif
        if(!completed || !ops.unmapAndDrain(lease.bus,counts[tag]*4096)){
            failed=true;return false;
        }
        if(retired)*retired|=((1ull<<run)-1)<<tag;
        for(unsigned i=0;i<run;++i)counts[tag+i]=0;
        return true;
    }
};
}
