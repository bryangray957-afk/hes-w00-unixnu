// SPDX-License-Identifier: GPL-2.0-only
#pragma once
#include <stdint.h>

// State belongs to a single VideoToolbox stream. Only the codec worker
// reports a fault. The guest message thread tests the deadline on input.
// No sleeping, polling, or allocation while recovering.
struct HesIrisRecovery {
    unsigned faults=0;
    bool retiring=false;
    uint64_t retryAt=0;
    void failed(uint64_t now,uint64_t eighthSecond){
        retiring=true;
        if(faults<5)++faults;
        const uint64_t delay=faults==1?0:eighthSecond<<(faults-2);
        retryAt=now+delay;
    }
    bool blocked(uint64_t now,bool resync)const{
        return retiring || (faults && resync && now<retryAt);
    }
    // Only examined when recovering an AV1 stream. Unlike normal decoding,
    // a new decoder has no reference slots for inter or show_existing frames.
    // Read at most 32 OBU headers, never the pixel payload. AV1 low-overhead
    // OBU sizes are unsigned LEB128. A reduced still picture is always key.
    static bool av1Key(const uint8_t *p,uint32_t bytes){
        if(!p || !bytes)return false;
        bool still=false;
        for(unsigned n=0;n<32 && bytes;++n){
            const uint8_t header=*p++;--bytes;
            if(header&0x81)return false;
            const unsigned kind=(header>>3)&15;
            if(header&4){
                if(!bytes || (*p&7))return false;
                ++p;--bytes;
            }
            uint64_t len=bytes;
            if(header&2){
                len=0;
                for(unsigned k=0;;++k){
                    if(!bytes || k==8)return false;
                    const uint8_t byte=*p++;--bytes;
                    len|=uint64_t(byte&127)<<(7*k);
                    if(!(byte&128))break;
                }
            }
            if(len>bytes)return false;
            if(kind==1){
                if(!len)return false;
                still=(*p&0x18)==0x18;
            }
            if(kind==3 || kind==6)return len && (still || !(*p&0xe0));
            p+=len;bytes-=uint32_t(len);
        }
        return false;
    }
};
