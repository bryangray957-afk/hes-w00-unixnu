// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <stdint.h>
#include <stddef.h>

// Dedicated input-only service connection. The ABI does not expose the
// capture DMA window, any playback memory, or a writable control doorbell.
enum {
    HesMicClientType = 0x484d4943u,
    HesMicMagic = 0x484d4301u,
    HesMicRate = 48000, HesMicPeriod = 3840, HesMicFrames = 65536,
    HesMicBlock = 16384, HesMicSlots = 8, HesMicDepth = 3,
    HesMicBytes = HesMicBlock + HesMicFrames*2
};
typedef struct {
    uint32_t magic,seq;
    uint64_t epoch,firstHost,written;
    uint8_t reserved[HesMicBlock-32];
    int16_t samples[HesMicFrames];
} HesMicRing;

#ifdef __cplusplus
static_assert(sizeof(HesMicRing)==HesMicBytes && offsetof(HesMicRing,samples)==HesMicBlock);
#else
_Static_assert(sizeof(HesMicRing)==HesMicBytes && offsetof(HesMicRing,samples)==HesMicBlock,"input layout");
#endif

// A single writer holds the service lock. Readers fail silent on a changed
// sequence or session. Plain scalar atomic loads keep this usable on the
// audio callback without locking or retaining the provider.
static inline void hes_mic_reset(HesMicRing *r,uint64_t epoch) {
    __atomic_add_fetch(&r->seq,1u,__ATOMIC_ACQ_REL);
    __atomic_store_n(&r->firstHost,0,__ATOMIC_RELAXED);
    __atomic_store_n(&r->written,0,__ATOMIC_RELAXED);
    for(unsigned i=0;i<HesMicFrames;i++)__atomic_store_n(r->samples+i,0,__ATOMIC_RELAXED);
    __atomic_store_n(&r->epoch,epoch,__ATOMIC_RELAXED);
    __atomic_add_fetch(&r->seq,1u,__ATOMIC_RELEASE);
}

static inline int hes_mic_publish(HesMicRing *r,uint64_t epoch,uint64_t firstHost,
                                  const int16_t *data,uint32_t frames) {
    if(!epoch || epoch!=__atomic_load_n(&r->epoch,__ATOMIC_ACQUIRE) || !data ||
       !frames || frames>HesMicPeriod || !firstHost)return 0;
    uint64_t n=__atomic_load_n(&r->written,__ATOMIC_RELAXED);
    if(n>UINT64_MAX-frames)return 0;
    __atomic_add_fetch(&r->seq,1u,__ATOMIC_ACQ_REL);
    if(!n)__atomic_store_n(&r->firstHost,firstHost,__ATOMIC_RELAXED);
    for(unsigned i=0;i<frames;i++){
        __atomic_store_n(r->samples+((n+i)%HesMicFrames),data[i],__ATOMIC_RELAXED);
    }
    __atomic_store_n(&r->written,n+frames,__ATOMIC_RELAXED);
    __atomic_add_fetch(&r->seq,1u,__ATOMIC_RELEASE);
    return 1;
}
#ifndef KERNEL
// Use the first completed DMA period as the sample-clock origin. Startup
// silence and expired data never alias the modulo ring.
static inline int hes_mic_read(const HesMicRing *r,uint64_t epoch,uint64_t fromHost,
                               double ticksPerFrame,float gain,float *out,uint32_t frames) {
    if(!out || frames>HesMicFrames)return 0;
    for(uint32_t i=0;i<frames;i++)out[i]=0;
    if(!r || !epoch || !(ticksPerFrame>0) || !(gain>=0 && gain<=4.0f))return 0;
    uint32_t seq=__atomic_load_n(&r->seq,__ATOMIC_ACQUIRE);
    uint64_t first=__atomic_load_n(&r->firstHost,__ATOMIC_RELAXED);
    uint64_t end=__atomic_load_n(&r->written,__ATOMIC_RELAXED);
    if((seq&1u) || !first || epoch!=__atomic_load_n(&r->epoch,__ATOMIC_RELAXED))return 0;
    double relative=fromHost>=first ? (double)(fromHost-first)/ticksPerFrame :
                                      -(double)(first-fromHost)/ticksPerFrame;
    if(!(relative>=-(double)frames && relative<(double)end && relative<0x1p62))return 0;
    int64_t t=(int64_t)(relative+(relative>=0?0.5:-0.5));
    int ok=0;
    for(uint32_t i=0;i<frames;i++,t++){
        if(t<0 || (uint64_t)t>=end || end-(uint64_t)t>HesMicFrames)continue;
        int16_t v=__atomic_load_n(r->samples+((uint64_t)t%HesMicFrames),__ATOMIC_RELAXED);
        float f=(float)v*(gain/32768.0f);
        out[i]=f>1.0f?1.0f:f< -1.0f?-1.0f:f;
        ok=1;
    }
    __atomic_thread_fence(__ATOMIC_ACQUIRE);
    if(seq!=__atomic_load_n(&r->seq,__ATOMIC_RELAXED)){
        for(uint32_t i=0;i<frames;i++)out[i]=0;
        return 0;
    }
    return ok;
}
#endif
