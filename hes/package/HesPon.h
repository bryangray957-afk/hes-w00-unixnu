#pragma once
#include <IOKit/IOLib.h>
static inline bool readPon(volatile uint32_t *channel,unsigned reg,uint8_t &value,
                           bool *denied=nullptr) {
    if(denied)*denied=false;
    // Like IcelandButtonsProbe, issue EXT_READL on a dedicated observer.
    channel[0]=(1u<<27)|(reg<<4);
    __asm__ volatile("dsb sy" ::: "memory");
    for(unsigned i=0;i<100;i++) {
        unsigned status=channel[2];
        if(status&0x7e) {
            // Treat either observer layout's DENIED bit as loss of access.
            if(denied)*denied=(status&0x24)!=0;
            return false;
        }
        if(status&1) {
            __asm__ volatile("dmb sy" ::: "memory");
            value=channel[6]&255;
            return true;
        }
        IODelay(1);
    }
    return false;
}
