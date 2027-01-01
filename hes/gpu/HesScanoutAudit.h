// SPDX-License-Identifier: MIT
#pragma once
#include "HesScanoutGuard.h"
#include "NativeAdrenoScanoutSync.h"

// The global import index marks the entire GPU mixed when any two imports
// partially overlap. NativeAdreno's per-surface audit can prove that an
// unrelated display buffer is still unambiguous. Use it only for a complete
// WindowServer write, in addition to the normal fence and lease checks.
// Accessed only under g.lock, never by the interrupt or the display reader.
struct HesScanoutAudit {
    using Guard=HesScanoutGuard;
    using Buffer=Guard::Buffer;
    // checkSurfacePages also checks the first invalid leaf after the extent.
    // This is an input to the software lookup only. It is never installed as
    // a translation table. The real DPU leaves must still match at claim().
    uint64_t leaves[Guard::Pages+1];

    // Initial state is uncached for profiles without import notifications.
    // Retained scanouts are checked again at each fence and claim. Only
    // reuse the index walk if every PFN still matches, including gaps.
    struct CheckedFrame {
        uint32_t page[Guard::Pages];
        unsigned n;
    } checked[Guard::Leases+1];
    bool tracked;
    unsigned cursor;
    uint64_t reused;
    void importsChanged(){
        for(auto &entry:checked)entry.n=0;
        tracked=true;
        cursor=0;
    }

    // An imported buffer can be smaller than a display surface. Reuse only
    // the scratch pages, never the display lease or the proof cache. The
    // caller holds the submit lock and supplies a budget for the whole job.
    template<class Memory,class Index>
    bool unmixed(const Memory &m,const Index &index,unsigned &remaining){
        const auto bytes=m.bytes();
        if(!m.imported() || !bytes || (bytes&4095u) ||
           (bytes>>12)>Guard::Pages || (bytes>>12)>remaining)return false;
        unsigned n=0;
        if(!Buffer::walk(m.spans(),m.spanCount(),bytes,[&](uint32_t pfn){
            if(!pfn || pfn>0xffffffu)return false;
            leaves[n++]=(uint64_t(pfn)<<12)|3u;
            return true;
        }))return false;
        remaining-=n;
        return disjoint(n,index);
    }

    template<class Index>
    bool disjoint(unsigned n,const Index &index){
        leaves[n]=0;
        // Serial zero always forces a walk of all physical pages.
        const NativeAdrenoScanoutSurface key{
            leaves[0]&~4095ull,leaves[n/2]&~4095ull,leaves[n-1]&~4095ull,0,n,0};
        return index.auditScanoutPages(key,leaves)==NativeAdrenoScanoutDisjoint;
    }

    template<class Submit>
    bool isolated(const Buffer &b,const Submit &submit){
        const unsigned n=b.pages;
        if(!Guard::framePages(n))return false;
        if(tracked){
            for(const auto &entry:checked){
                if(entry.n==n && !__builtin_memcmp(entry.page,b.page,n*sizeof(b.page[0]))){
                    ++reused;
                    return true;
                }
            }
        }
        for(unsigned i=0;i<n;++i){
            // NativeAdrenoScanoutSync uses a 36-bit PA mask. Never truncate.
            if(!b.page[i] || b.page[i]>0xffffffu)return false;
            leaves[i]=(uint64_t(b.page[i])<<12)|3u;
        }
        if(!disjoint(n,submit))return false;
        if(tracked){
            auto &entry=checked[cursor++%(Guard::Leases+1)];
            __builtin_memcpy(entry.page,b.page,n*sizeof(b.page[0]));
            entry.n=n;
        }
        return true;
    }

#ifdef HES_QUEUED_SCANOUT
    // A WindowServer pass may read a large set of unrelated imports.
    // writer() has already invalidated every retained surface touched
    // by any resolved write. Recheck the remaining candidates themselves
    // under g.lock, without certifying the job for overlap or publication.
    template<class Submit>
    bool retainedIsolated(const Guard &g,const Submit &submit,uint32_t fence,
                          uint32_t epoch,bool auditedNew){
        if(!g.manifestChecked || g.multiple || g.blocked ||
           bool(g.draft)!=auditedNew || !submit.hasPartialImportedAlias())return false;
        constexpr unsigned total=Guard::Leases*Guard::Pages;
        unsigned budget=total;
        const auto check=[&](const Buffer *b){
            if(!b)return true;
            if(b->pages>budget || !g.advancePrior(b,fence,epoch))return false;
            budget-=b->pages;
            return isolated(*b,submit);
        };
        return check(g.proof) && check(g.prior[0].frame) && check(g.prior[1].frame) &&
               budget!=total;
    }
#endif

    template<class Submit,class Target>
    const Target *writer(const Guard &g,const Submit &submit,const Target *writes,unsigned count){
        if(!g.draft || g.multiple || !writes || !count || !submit.hasPartialImportedAlias())return nullptr;
        const Buffer &b=*g.draft;
        const unsigned n=b.pages;
        if(!Guard::framePages(n))return nullptr;
        const Target *found=nullptr;
        for(unsigned i=0;i<count;++i){
            const auto &w=writes[i];
            if(w.byte_len!=uint64_t(n)*4096 || w.first_pa!=(uint64_t(b.page[0])<<12) ||
               w.mid_pa!=(uint64_t(b.page[n/2])<<12) || w.last_pa!=(uint64_t(b.page[n-1])<<12))continue;
            if(found)return nullptr;
            found=&w;
        }
        return found && isolated(b,submit)?found:nullptr;
    }
};
extern HesScanoutAudit hesScanoutAudit;
