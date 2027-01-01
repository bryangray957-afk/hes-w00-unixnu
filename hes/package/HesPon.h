#pragma once
#include <IOKit/IOLib.h>
static inline bool readPon(volatile uint32_t *channel,unsigned reg,uint8_t &value) {
    // Like IcelandButtonsProbe, issue EXT_READL on a dedicated observer.
    channel[0]=(1u<<27)|(reg<<4);
    __asm__ volatile("dsb sy" ::: "memory");
    for(unsigned i=0;i<100;i++) {
        unsigned status=channel[2];
        if(status&0x7e) return false;
        if(status&1) {
            __asm__ volatile("dmb sy" ::: "memory");
            value=channel[6]&255;
            return true;
        }
        IODelay(1);
    }
    return false;
}
