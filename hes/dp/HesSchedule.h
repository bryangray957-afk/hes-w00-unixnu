// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <stdint.h>
namespace hesdp {
// Cache only for the lifetime of a prepared descriptor. These addresses
// have the same 4 KiB granularity as NativeAdrenoWriteTarget. They never
// become IO virtual addresses or leave the kernel.
struct Producer {
    uint64_t first=0,middle=0,last=0;
    bool valid() const {return first && middle && last;}
    template<class Segment> void capture(uint64_t length,Segment read){
        *this={};
        if(length<4096 || (length&4095))return;
        auto page=[&](uint64_t off){
            uint64_t n=0,pa=read(off,n);
            return n>=4096 && !(pa&4095) && pa<(1ULL<<40) ? pa : uint64_t(0);
        };
        first=page(0);
        middle=page((length>>1)&~4095ull);
        last=page(length-4096);
        if(!valid())*this={};
    }
};
// Interval hints from the hardware line counter. The controller's frame
// counter, flush bits and both current-address registers remain decisive.
inline unsigned nextCheck(unsigned vtotal,unsigned rate,unsigned line,bool rolled){
    if(rolled)return 60;
    if(!vtotal || line>=vtotal || rate<23000 || rate>241000)return 500;
    const uint64_t us=uint64_t(vtotal-line)*1000000000ull/(uint64_t(vtotal)*rate);
    return us>1800?1000:us>500?200:60;
}
inline unsigned splitWait(unsigned vtotal,unsigned rate,unsigned line){
    if(vtotal<=32 || rate<23000 || rate>241000 || line>=vtotal ||
       (line>=8 && line<vtotal-24))return 0;
    const uint64_t lines=(line<8?0u:vtotal)+8u-line;
    const uint64_t us=lines*1000000000ull/(uint64_t(vtotal)*rate);
    return us>1900?1900:unsigned(us)+20;
}
}
