// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <stdint.h>
namespace hes {
// gcc-canoe .117, QUP1 and QUP4 SE3 share the same RCG frequency table. Keep the existing RCG and its parent;
// adapt only the local serial divider. Non-XO timings use the stock
// 400 kHz counters at up to 9.6 MHz. Unknown firmware is untouched.
inline unsigned serialDiv(uint32_t cfg,uint32_t m,uint32_t n){
    const unsigned v=cfg&0x371fu;
    if(v<=1)return 1;
    if(v==0x609)return 7;   // 60 MHz
    if(v==0x607)return 8;   // 75 MHz
    if(v==0x111)return 7;   // 66 2/3 MHz
    if(v==0x10b)return 11;  // 100 MHz
    if(v!=0x2601)return 0;
    struct Fraction {unsigned num,den,div;};
    constexpr Fraction rates[]={{384,15625,1},{768,15625,2},{1536,15625,4},
        {8,75,4},{4,25,5},{64,375,6},{4,15,9},{8,25,10}};
    m&=0xffffu;
    for(const auto &r:rates)if(m==r.num && ((~n)&0xffffu)+m==r.den)return r.div;
    return 0;
}
}
