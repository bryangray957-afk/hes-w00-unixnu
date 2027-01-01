// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include "HesManifestIndex.h"

namespace HesPipelinePolicy {
// nextHandle() never reuses a handle. A hole (even an already removed
// import) makes this proof fail. Bound work in the locked dispatch path.
template<class Lookup>
inline bool privateGrowth(uint64_t first,uint64_t next,Lookup lookup) {
    if(!first || next<first || next-first>32)return false;
    for(auto h=first;h<next;++h) {
        const auto *m=lookup(h);
        if(!m || m->handle!=h || !m->memory || m->upper || !m->spans ||
           m->mapped_spans!=m->spans || m->alias_flags || m->alias_peers ||
           m->maint_pins || m->jobs || m->gpu_write_jobs || !m->memory->system() ||
           m->memory->imported() || !m->memory->backed() || m->memory->quarantined())return false;
    }
    return true;
}

inline bool complete(const NativeAdrenoSubmitManifest &m) {
    if(!m.has_manifest || !m.complete || m.reasons || !m.count ||
       m.count>HesManifestIndex::Capacity)return false;
    for(unsigned i=0;i<m.count;++i){
        const auto &e=m.entries[i];
        if(!e.vm_handle || !e.page_count || !(e.access&3) || (e.access&~3u))return false;
    }
    return true;
}

// publishMappedScoped maintains the envelope including read entries and
// holes. collectAcquireScoped and synchronous acquireImportedScoped use a
// subset (writes only). Compare the two *complete* envelopes in 4K pages.
// A pairwise check would miss maintenance performed in a hole.
struct Envelope {
    uint64_t lo=~uint64_t(0),hi=0;
    void collect(const NativeAdrenoSubmitManifest &m,uint64_t h){
        for(unsigned i=0;i<m.count;++i){
            const auto &e=m.entries[i];
            if(e.vm_handle!=h)continue;
            const uint64_t start=e.offset_pages,end=start+e.page_count;
            if(start<lo)lo=start;
            if(end>hi)hi=end;
        }
    }
};

template<class Permit>
inline bool independent(const NativeAdrenoSubmitManifest &a,
                        const NativeAdrenoSubmitManifest &b,Permit permit) {
    if(!complete(a) || !complete(b))return false;
    const HesManifestIndex index(a,b.count);
    for(unsigned i=0;i<b.count;++i){
        const auto &y=b.entries[i];
        for(unsigned j=index.first(y.vm_handle);j<a.count;j=index.next(j)){
            const auto &x=a.entries[j];
            if(x.vm_handle==y.vm_handle && ((x.access|y.access)&2u)){
                if(!permit(y.vm_handle))return false;
                break; // permit covers all entries for this handle
            }
        }
    }
    return true;
}
inline bool independent(const NativeAdrenoSubmitManifest &a,const NativeAdrenoSubmitManifest &b){
    return independent(a,b,[](uint64_t){return false;});
}

// Used inside the locked VM resolver, after alias expansion. No pointers
// survive publication. Bound the slow path independently of manifest size.
struct Comparison {
    const NativeAdrenoSubmitManifest *prior[2]{};
    bool desktop=false,passed=false,ranged=false;
    template<class Lookup>
    void compare(const NativeAdrenoSubmitManifest &next,Lookup lookup){
        passed=ranged=false;
        if(!prior[0])return;
        bool any=false;
        for(const auto *p:prior){
            if(!p)break;
            uint64_t seen[8];
            unsigned n=0;
            if(!independent(*p,next,[&](uint64_t h){
                if(!desktop)return false;
                for(unsigned i=0;i<n;++i)if(seen[i]==h)return true;
                if(n==8)return false;
                Envelope a,b;
                a.collect(*p,h);b.collect(next,h);
                if(a.lo>=a.hi || b.lo>=b.hi || (a.lo<b.hi && b.lo<a.hi))return false;
                const auto *m=lookup(h);
                if(!m || m->handle!=h || !m->memory || !m->memory->imported() ||
                   !m->memory->backed() || m->memory->quarantined() || m->upper ||
                   !m->spans || m->mapped_spans!=m->spans || m->maint_pins ||
                   m->alias_flags || m->alias_peers)return false;
                const uint64_t bytes=m->memory->bytes();
                if((bytes&4095) || a.hi>(bytes>>12) || b.hi>(bytes>>12))return false;
                seen[n++]=h;
                return true;
            }))return;
            any|=n!=0;
        }
        passed=true;ranged=any;
    }
};
}
