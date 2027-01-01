// SPDX-License-Identifier: MIT
#pragma once
#include <stddef.h>
#include <stdint.h>
#include <string.h>

// A reservation is charged to the existing idle byte and object limits.
// Except for fill(), these operations run under the owned pool lock.
// A retired BO is absent from the searchable pool for the entire fill.
struct HesReadyTexture {
    uint64_t generation=1, reserved=0;
    bool scheduled=false;
    static constexpr uint64_t settleNs=48000000, ttlNs=6000000000;
    static constexpr uint64_t minimum=4ULL<<20, maximum=48ULL<<20;
    template<class Entry>
    static bool eligible(const Entry &e){
        return e.kind==NM_RES_TEXTURE_2D && e.layout==NM_LAYOUT_UBWC_4 &&
            e.sampleCount==1 && e.epoch && e.res.token_id && e.res.cpu_ptr &&
            e.allocBytes>=minimum && e.allocBytes<=maximum &&
            e.allocBytes==e.res.size_bytes && !(uintptr_t(e.res.cpu_ptr)&4095u) &&
            !(e.allocBytes&4095u) && !e.hsAttempted;
    }
    bool request(){
        if(scheduled)return false;
        return scheduled=true;
    }
    size_t count()const{return reserved?1:0;}
    void purge(){++generation;}
    template<class Pool,class Entry>
    bool claim(Pool &idle,uint64_t now,uint64_t epoch,Entry &out,uint64_t &ticket){
        if(reserved)return false;
        for(auto it=idle.begin();it!=idle.end();++it){
            if(it->epoch!=epoch || !eligible(*it) || it->idleSinceNs>now ||
               now-it->idleSinceNs<settleNs || now-it->idleSinceNs>=ttlNs)continue;
            out=*it;
            out.hsAttempted=true;
            idle.erase(it);
            reserved=out.allocBytes;
            ticket=generation;
            return true;
        }
        return false;
    }
    // Finish is the only path that returns a detached token to the pool.
    // Recheck descriptor lifetime even on an unsuccessful prefill. A
    // purge resets the byte counter independently and cancels the ticket.
    template<class Pool,class Entry>
    bool finish(Pool &idle,uint64_t &bytes,const Entry &item,uint64_t ticket,
                uint64_t epoch,bool closing,uint64_t now){
        const bool valid=reserved && reserved==item.allocBytes;
        reserved=0;
        if(ticket!=generation)return false;
        if(!valid || closing || item.epoch!=epoch || now<item.idleSinceNs ||
           now-item.idleSinceNs>=ttlNs || bytes<item.allocBytes){
            bytes=bytes>=item.allocBytes?bytes-item.allocBytes:0;
            return false;
        }
        idle.push_back(item);
        return true;
    }
    // Only used for a lease checked by the backend as WC + GPU NC. The
    // normal consumer still writes the UBWC flags and marks CPU ownership.
    static void fill(void *ptr,size_t bytes){
        memset(ptr,0,bytes);
#if defined(__aarch64__)
        __asm__ volatile("dsb sy" ::: "memory");
#endif
    }
};
