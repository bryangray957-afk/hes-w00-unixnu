// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <stdbool.h>
#include <stdint.h>

// SM8850 DPTX0 SST, RGB888. The interface clock and the DMA split must
// agree on the pixel width. The sink always sees full-width DP timings.
static inline bool hes_dp_wide(uint32_t w,uint32_t pclk)
{
    return w>2560 || pclk>340000;
}
static inline bool hes_dp_mode_safe(uint32_t w,uint32_t h,uint32_t ht,uint32_t vt,
                                   uint32_t hfp,uint32_t vfp,uint32_t hsw,uint32_t vsw,
                                   uint32_t pclk,uint32_t mhz)
{
    if (w<640 || w>3840 || h<480 || h>2560 || w*h>8388608u ||
        ht>65535 || vt>65535 || !hsw || !vsw || hsw>32767 || vsw>32767 ||
        ht<=w || vt<=h || hfp>=ht-w || vfp>=vt-h ||
        hsw>ht-w-hfp || vsw>vt-h-vfp || !pclk || pclk>675000 ||
        mhz<23000 || mhz>241000) return false;
    // Width counters are halved in the wide interface. The clock
    // divider uses a rational M/N, so odd kHz is representable too.
    if (hes_dp_wide(w,pclk) && ((w|ht|hsw)&1u)) return false;
    const uint64_t pixels=(uint64_t)ht*vt;
    return (uint64_t)pclk*1000000u/pixels==mhz;
}
