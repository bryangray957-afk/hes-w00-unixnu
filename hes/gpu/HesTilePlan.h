// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <stdint.h>

// Input is the aligned upper bound after the normal attachment and GMEM
// allocation checks. At one or two tiles there are only three possible
// grids. Preserve the original tie break (smaller width on equal aspect).
static inline bool hesSmallGrid(uint32_t w,uint32_t h,uint32_t maxW,uint32_t maxH,
    uint32_t aw,uint32_t ah,uint32_t pixels,bool wide,
    uint32_t &bw,uint32_t &bh,uint32_t &tiles) {
    if(!w || !h || maxW<w || maxH<h || !aw || !ah ||
       maxW>16416 || maxH>16384 || maxW-w>=aw || maxH-h>=ah)return false;
    if(maxW*maxH<=pixels){
        bw=maxW;bh=maxH;tiles=1;
        return true;
    }
    if(maxW*maxH>2ull*pixels)return false;
    const auto aspect=[](uint32_t x,uint32_t y){return x>y?x-y:y-x;};
    // 2 columns, 1 row. Every legal width gives the same full height.
    const auto lo=((maxW/aw+1)/2)*aw;
    const auto hi=(pixels/maxH/aw)*aw;
    const bool columns=lo<=hi;
    // 1 column, 2 rows. The original planner takes the tallest legal row.
    const auto rowH=(pixels/maxW/ah)*ah;
    const bool rows=2*rowH>=h;
    if(!columns && !rows)return false;
    uint32_t x=lo;
    if(columns && !wide){
        const auto closest=((maxH+(aw-1)/2)/aw)*aw;
        x=closest<lo?lo:closest>hi?hi:closest;
    }
    const bool vertical=rows && (!columns || wide || aspect(maxW,rowH)<aspect(x,maxH));
    bw=vertical?maxW:x;
    bh=vertical?rowH:maxH;
    tiles=2;
    return true;
}
