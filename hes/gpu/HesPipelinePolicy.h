// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include "HesManifestIndex.h"

namespace HesPipelinePolicy {
// No pointers survive a dispatch. A successful issue records its exact
// fence, address space, reset generation, cache policy and import epoch.
// Under g.lock, mapping or removing an import in *any* VM invalidates
// the epoch. Four slots cover the two predecessors and the new request.
constexpr unsigned WorkMask=7;
constexpr unsigned UnknownMode=~0u;
struct ImportWindow {
    struct Stamp {
        uint64_t root,imports;
        uint32_t fence,recovery,mode;
    };
    Stamp slots[4]{};
    void record(uint32_t fence,uint64_t root,uint32_t recovery,uint64_t imports,uint32_t mode){
        slots[fence&3]={root,imports,fence,recovery,mode};
    }
    unsigned modeAt(uint32_t fence,uint64_t root,uint32_t recovery,uint64_t imports)const{
        const auto &s=slots[fence&3];
        return fence && root && imports && s.fence==fence && s.root==root &&
            s.recovery==recovery && s.imports==imports?s.mode:UnknownMode;
    }
    void clear(){for(auto &s:slots)s={};}
};

template<class Mapping>
inline bool stable(const Mapping *m,uint64_t h){
    return m && m->handle==h && m->memory && !m->upper && m->spans &&
        m->mapped_spans==m->spans && !m->alias_flags && !m->alias_peers &&
        !m->maint_pins && m->memory->backed() && !m->memory->quarantined();
}
template<class Mapping>
inline bool privateMapping(const Mapping *m,uint64_t h){
    return stable(m,h) && !(m->work&WorkMask) && !m->gpu_write_jobs &&
        m->memory->system() && !m->memory->imported();
}

// Handles are monotonic. A missing mapping can only be ignored when
// the entire outstanding chain has seen exactly the same import set.
// Never turn an ineligible, live mapping into a hole in the lookup.
template<class Lookup>
inline bool privateGrowth(uint64_t first,uint64_t next,Lookup lookup,bool unchanged=false) {
    if(!first || next<first || next-first>(unchanged?128u:32u))return false;
    for(auto h=first;h<next;++h){
        const auto *m=lookup(h);
        if(!m && unchanged)continue;
        if(!privateMapping(m,h) || m->jobs)return false;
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
    unsigned access=0;
    bool ordered=true;
    void collect(const NativeAdrenoSubmitManifest &m,uint64_t h,const HesManifestIndex &idx){
        uint32_t last=0;
        for(unsigned i=idx.first(h);i<m.count;i=idx.next(i)){
            const auto &e=m.entries[i];
            if(e.vm_handle!=h)continue;
            const uint64_t start=e.offset_pages,end=start+e.page_count;
            ordered&=start>=last;last=e.offset_pages;access|=e.access;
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
    // One bit per first exact match, never per hash bucket.
    uint64_t seen[(HesManifestIndex::Capacity+63)/64]{};
    for(unsigned i=0;i<b.count;++i){
        const auto &y=b.entries[i];
        unsigned first=a.count;
        for(unsigned j=index.first(y.vm_handle);j<a.count;j=index.next(j)){
            const auto &x=a.entries[j];
            if(x.vm_handle!=y.vm_handle)continue;
            if(first==a.count)first=j;
            const uint64_t bit=uint64_t(1)<<(first&63);
            auto &word=seen[first>>6];
            if(word&bit)break;
            if((x.access|y.access)&2u){
                if((x.offset_pages<uint64_t(y.offset_pages)+y.page_count &&
                    y.offset_pages<uint64_t(x.offset_pages)+x.page_count) ||
                   !permit(y.vm_handle,index))return false;
                word|=bit;
                break; // permit covers all entries for this handle
            }
        }
    }
    return true;
}
inline bool independent(const NativeAdrenoSubmitManifest &a,const NativeAdrenoSubmitManifest &b){
    return independent(a,b,[](uint64_t,const HesManifestIndex &){return false;});
}

// Only mappings with no CPU publish/acquire/reassert work can use the
// actual ranges. A read/read intersection is harmless. Ranges in a
// maintained BO must still compare the full envelopes, including gaps.
// Check writes in A against every access in B. In page order the
// B cursor only advances, even for nested read intervals. Run the
// opposite direction separately for B's writes. A disordered manifest
// has a shared cap on extra comparisons before taking the safe wait.
inline bool writeSegments(const NativeAdrenoSubmitManifest &a,const HesManifestIndex &ai,
                          const NativeAdrenoSubmitManifest &b,const HesManifestIndex &bi,
                          uint64_t h,bool ordered,unsigned &budget){
    unsigned cursor=bi.first(h);
    for(unsigned i=ai.first(h);i<a.count;i=ai.next(i)){
        const auto &x=a.entries[i];
        if(x.vm_handle!=h || !(x.access&2u))continue;
        if(!ordered)cursor=bi.first(h);
        for(;cursor<b.count;cursor=bi.next(cursor)){
            if(!ordered){
                if(!budget)return false;
                --budget;
            }
            const auto &y=b.entries[cursor];
            if(y.vm_handle!=h || uint64_t(y.offset_pages)+y.page_count<=x.offset_pages)continue;
            if(y.offset_pages<uint64_t(x.offset_pages)+x.page_count)return false;
            if(ordered)break;
        }
        if(ordered && cursor>=b.count)return true;
    }
    return true;
}

// The VM resolver calls observe() after sync and compares only after
// alias expansion. Uncertain generations retain the conservative path.
struct Comparison {
    const NativeAdrenoSubmitManifest *prior[2]{};
    unsigned cachedMode[2]{UnknownMode,UnknownMode},mode=UnknownMode;
    bool desktop=false,passed=false,ranged=false,exact=false;
    void observe(unsigned current){
        mode=current;
        exact=desktop && prior[0] && mode!=UnknownMode && cachedMode[0]==mode &&
              (!prior[1] || cachedMode[1]==mode);
    }
    template<class Lookup>
    void compare(const NativeAdrenoSubmitManifest &next,Lookup lookup){
        passed=ranged=false;
        if(!prior[0])return;
        bool any=false,indexed=false;
        HesManifestIndex nextIndex;
        unsigned budget=2048;
        for(const auto *p:prior){
            if(!p)break;
            if(!independent(*p,next,[&](uint64_t h,const HesManifestIndex &index){
                if(!desktop)return false;
                const auto *m=lookup(h);
                if(!stable(m,h) || (!m->memory->imported() && !(exact && privateMapping(m,h))))return false;
                Envelope a,b;
                if(!indexed){nextIndex.reset(next,next.count);indexed=true;}
                a.collect(*p,h,index);b.collect(next,h,nextIndex);
                const uint64_t bytes=m->memory->bytes();
                if((bytes&4095) || a.lo>=a.hi || b.lo>=b.hi ||
                   a.hi>(bytes>>12) || b.hi>(bytes>>12))return false;
                any=true;
                if(a.hi<=b.lo || b.hi<=a.lo)return true;
                if(!exact || (m->work&WorkMask) || m->gpu_write_jobs)return false;
                const bool ordered=a.ordered && b.ordered;
                return (!(a.access&2u) || writeSegments(*p,index,next,nextIndex,h,ordered,budget)) &&
                       (!(b.access&2u) || writeSegments(next,nextIndex,*p,index,h,ordered,budget));
            }))return;
        }
        passed=true;ranged=any;
    }
};
}
