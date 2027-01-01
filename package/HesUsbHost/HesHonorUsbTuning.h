// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <stdint.h>
#include <stddef.h>
#define HES_HONOR_QMP_BYTES (8U+166U*4U)
static inline bool hes_honor_qmp_decode(const uint8_t *raw,size_t bytes,unsigned short out[166][2]){
    static const uint8_t magic[]={'H','E','S','Q','M','P','0','1'};
    if(!raw || !out || bytes!=HES_HONOR_QMP_BYTES)return false;
    for(unsigned i=0;i<8;++i)if(raw[i]!=magic[i])return false;
    // Validate all rows before modifying the live table. Duplicate writes
    // and their order are meaningful strobes, so never sort or deduplicate.
    for(unsigned i=0;i<166;++i){
        const unsigned o=raw[8+4*i]|(unsigned(raw[9+4*i])<<8);
        const unsigned v=raw[10+4*i]|(unsigned(raw[11+4*i])<<8);
        if((o&3) || o<0x1000 || o>0x2144 || v>255)return false;
    }
    for(unsigned i=0;i<166;++i){
        out[i][0]=raw[8+4*i]|(unsigned(raw[9+4*i])<<8);
        out[i][1]=raw[10+4*i]|(unsigned(raw[11+4*i])<<8);
    }
    return true;
}
