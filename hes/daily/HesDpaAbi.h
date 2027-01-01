// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <stdint.h>
// Independent of the M6 internal speaker and AMIC1 connections.
// No DMA buffers, addresses or mixer controls are shared with userland.
enum {
    HesDpaClientType=0x48445041u, HesDpaMagic=0x44504131u, HesDpaBlock=16384,
    HesDpaRate=48000, HesDpaFrames=16384, HesDpaPeriod=480, HesDpaMax=5760,
    HesDpaBytes=HesDpaBlock+HesDpaFrames*4
};
typedef struct {
    uint32_t magic,attached,stream,ready;
    uint64_t produced,consumed;
    uint8_t reserved[HesDpaBlock-32];
    int16_t pcm[HesDpaFrames][2];
} HesDpaRing;
#ifdef __cplusplus
static_assert(sizeof(HesDpaRing)==HesDpaBytes && !(HesDpaBytes%16384));
#else
_Static_assert(sizeof(HesDpaRing)==HesDpaBytes,"DP audio ABI");
#endif
