// SPDX-License-Identifier: MIT
#pragma once
#include "HesPipelinePolicy.h"
#include "HesScanoutAudit.h"
#include "HesImportProofs.h"

// One resolver at a time, under g.lock. Discard the result at the end of
// this submit. An import or unmap in ANY process can change the next one.
struct HesImportScope {
    const NativeAdrenoGlobalImportIndex *index;
    bool clear,privateOnly;
    // Live only between the producer's snapshot and its synchronous audit.
    uint64_t firstNew=0;
    bool privateGrowth=false;
    HesPipelinePolicy::Comparison comparison{};

    template<class Lookup>
    void inspect(const NativeAdrenoSubmitManifest &list, bool noImports,
                 HesScanoutAudit &audit, Lookup lookup,HesImportProofs *proofs=nullptr,uint64_t root=0){
        if(!index || !list.has_manifest || !list.complete || list.reasons ||
           index->degraded())return;
        if(!list.count){
            // Even a valid empty manifest cannot stand in for a missing
            // resource list. Require a VM with no imported mappings at all.
            privateOnly=noImports;
            return;
        }
        if(!index->hasPartialAlias() || noImports || !index->liveImports() ||
           !HesPipelinePolicy::complete(list))return;
        unsigned remaining=2*HesScanoutGuard::Pages;
        uint8_t checked[32]{};
        for(unsigned i=0;i<list.count;++i){
            const auto &e=list.entries[i];
            const auto *memory=lookup(e.vm_handle);
            if(!memory || uint64_t(e.offset_pages)+e.page_count>(memory->bytes()>>12))return;
            // Cover the entire backing, including gaps between ranges.
            // Interleaved ranges can reuse a whole-BO proof, never the
            // per-entry bounds check above. A collision costs a fresh check.
            auto &slot=checked[HesManifestIndex::bucket(e.vm_handle)&31];
            if(slot && list.entries[slot-1].vm_handle==e.vm_handle)continue;
            if(!(proofs?proofs->check(*memory,*index,remaining,audit,root,e.vm_handle):
                         audit.unmixed(*memory,*index,remaining)))return;
            slot=uint8_t(i+1);
        }
        clear=true;
    }
};
extern HesImportScope hesImportScope;
extern HesImportProofs hesImportProofs;
