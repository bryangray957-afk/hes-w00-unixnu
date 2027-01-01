// SPDX-License-Identifier: MIT
#pragma once
#include <dispatch/dispatch.h>
#include <stdint.h>
#include <string.h>

// The caller holds a detached, retired pool entry. Only clear owned
// storage. Slices share neither pages nor state and all return before
// the layout is checked and the flags and cache are published.
struct HesParallelReset {
    static constexpr size_t page=4096, threshold=4u<<20, limit=48u<<20;
    struct Parts { unsigned char *base; size_t bytes,chunk; };
    static void clear(void *opaque,size_t i){
        const auto &p=*static_cast<const Parts *>(opaque);
        const size_t start=i*p.chunk;
        if(start>=p.bytes)return;
        const size_t left=p.bytes-start;
        memset(p.base+start,0,left<p.chunk?left:p.chunk);
    }
    static void run(void *ptr,size_t bytes,bool exact){
        if(!ptr || !bytes)return;
        if(!exact || bytes<threshold || bytes>limit || (uintptr_t(ptr)&(page-1))){
            memset(ptr,0,bytes);
            return;
        }
        // Baldur R159 divides a synchronous cache operation into four
        // disjoint regions. Here only the zero fill is divided. No helper
        // can call the renderer, wait for a fence, or acquire a pool lock.
        const size_t pieces=bytes<(8u<<20)?2u:4u;
        const size_t chunk=((bytes+pieces-1)/pieces+page-1)&~(page-1);
        Parts parts{static_cast<unsigned char *>(ptr),bytes,chunk};
        dispatch_apply_f(pieces,dispatch_get_global_queue(QOS_CLASS_USER_INITIATED,0),
                         &parts,clear);
    }
};
