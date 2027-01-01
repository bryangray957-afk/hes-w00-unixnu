#pragma once
#include <stdint.h>
#include <stddef.h>
#include <string.h>

namespace hes {
struct Range {uint64_t base,bytes;};
constexpr Range audioSensors{0xafd00000,0x70000};
constexpr Range wlan{0xb0000000,0x8000000};

// DarwinBoot supplies packed, possibly unaligned 64-bit pairs. Require the
// complete arena in the explicit keep list and reject any free-list overlap.
// Walk adjacent pieces without treating a gap as RAM.
inline bool separate(Range arena,const void *data,size_t size){
    if(!data || !size || size%16 || size>64*16 || !arena.bytes ||
       arena.bytes>UINT64_MAX-arena.base)return false;
    const auto *p=static_cast<const uint8_t *>(data);
    for(size_t i=0;i<size;i+=16){
        Range r;
        memcpy(&r,p+i,sizeof r);
        if(!r.bytes)continue;
        if((r.base|r.bytes)&4095 || r.bytes>UINT64_MAX-r.base)return false;
        if(arena.base<r.base+r.bytes && r.base<arena.base+arena.bytes)return false;
    }
    return true;
}
inline bool covered(Range arena,const void *data,size_t size){
    if(!data || !size || size%16 || size>64*16 || !arena.bytes ||
       arena.bytes>UINT64_MAX-arena.base)return false;
    const auto *p=static_cast<const uint8_t *>(data);
    uint64_t cursor=arena.base;
    for(size_t pass=0;pass<size/16;pass++){
        uint64_t end=cursor;
        for(size_t i=0;i<size;i+=16){
            Range r;
            memcpy(&r,p+i,sizeof r);
            if(!r.bytes)continue;
            if((r.base|r.bytes)&4095 || r.bytes>UINT64_MAX-r.base)return false;
            if(r.base<=cursor && r.base+r.bytes>end)end=r.base+r.bytes;
        }
        if(end==cursor)return false;
        if(end>=arena.base+arena.bytes)return true;
        cursor=end;
    }
    return false;
}
}
