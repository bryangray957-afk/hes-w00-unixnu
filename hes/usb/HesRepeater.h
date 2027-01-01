// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <stdint.h>
namespace hesusb {
// PMIH010x PPID 0x7fd. Firmware already enables the repeater. Keep
// EN_CTL and its rails intact, switch only the .117 host eye settings
// and FORCE_EN_5/FORCE_VAL_5. Undo the exact bytes read before OTG.
struct Repeater {
    static constexpr unsigned count=12;
    uint8_t saved[count]{};
    unsigned dirty=0;
    static constexpr uint8_t offset(unsigned i){
        return i<10?uint8_t(0x50+i):i==10?0xe8:0xed;
    }
    template<class Bus> bool restore(Bus &bus){
        bool ok=true;
        for(unsigned j=count;j;j--){
            const unsigned i=j-1,bit=1u<<i;
            if(!(dirty&bit))continue;
            uint8_t current=0;
            if(!bus.read(offset(i),current)){ok=false;continue;}
            const uint8_t mask=i<10?255:64;
            const uint8_t target=uint8_t((current&~mask)|(saved[i]&mask));
            if((current!=target && !bus.write(offset(i),target)) ||
               !bus.read(offset(i),current) || current!=target){ok=false;continue;}
            dirty&=~bit;
        }
        return ok;
    }
    template<class Bus> bool enter(Bus &bus,const uint8_t (&host)[10]){
        if(dirty)return false;
        uint8_t en=0,st=0;
        auto ready=[&](){
            return bus.read(0x46,en) && bus.read(8,st) && en!=255 && st!=255 && (en&st&128);
        };
        if(!ready())return false;
        for(unsigned i=0;i<count;i++)
            if(!bus.read(offset(i),saved[i]) || saved[i]==255)return false;
        for(unsigned i=0;i<count;i++){
            const uint8_t target=i<10?host[i]:uint8_t(saved[i]|64);
            if(target==saved[i])continue;
            uint8_t check=0;
            if(!bus.read(offset(i),check) || check!=saved[i]){restore(bus);return false;}
            // Even a timed-out command may have reached the bus.
            dirty|=1u<<i;
            if(!bus.write(offset(i),target) || !bus.read(offset(i),check) || check!=target){
                restore(bus);return false;
            }
        }
        if(!ready()){restore(bus);return false;}
        return true;
    }
};
}
