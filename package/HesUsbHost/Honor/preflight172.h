#pragma once
#include "../HesHonorMmio.h"
#include <stdint.h>
namespace hesusb {
// Read-only, relative to DWC3 + 0xc000. Never follow inherited bus pointers.
struct Preflight172 {
    // During the stopped clock handoff only. DSTS[23] (COREIDLE) can
    // assert when the last bootloader command retires. It never replaces
    // DEVCTRLHLT. Keep DCNRD, save/restore and failed reads visible.
    static constexpr uint32_t clockStatus(uint32_t status){
        return status!=~0u && (status&(1u<<22)) ?
            status&~(0x003fffffu|(1u<<23)) : status;
    }
    // DWC3 DSTS.SOFFN is a 14-bit frame counter. It can move between
    // reads of a halted controller. Never normalize a running controller
    // or a failed read. Speed, FIFO, link, HALT and upper bits still match.
    static constexpr uint32_t stoppedStatus(uint32_t status){
#ifdef HES_USB_DUAL_ROLE
        if(status!=~0u && (status&(1u<<22)))return status&~(0x3fffu<<3);
#endif
        return status;
    }
    // A stopped .117 gadget leaves INTMASK asserted with zero length.
    // Both address halves and GEVNTCOUNT must still be checked separately.
    static constexpr bool disabledSize(uint32_t size){
#ifdef HES_USB_DUAL_ROLE
        return (size&0x7fffffffu)==0;
#else
        return size==0;
#endif
    }
    uint32_t first[12]{};
    unsigned flags=0;
    template<class Read> void sample(Read read,bool initial,unsigned *changed=nullptr){
        constexpr unsigned offsets[]={0x700,0x704,0x708,0x70c,0x720,0x80c,0x81c,
                                      0x400,0x404,0x408,0x40c,0x110};
        uint32_t v[12];
        for(unsigned i=0;i<12;i++){
            v[i]=read(offsets[i]);
            if(v[i]==~0u)flags|=1;
            if(initial)first[i]=v[i];
            else if(i==3 ? stoppedStatus(first[i])!=stoppedStatus(v[i]) : first[i]!=v[i]){
                flags|=2;
                if(changed)*changed|=1u<<i;
            }
        }
        if(v[1]&0xc0000000u || !(v[3]&(1u<<22)))flags|=4;
        if(v[4])flags|=8;
        if(v[5]&0x400)flags|=16;
        if(v[6]&0x400)flags|=32;
        if(!disabledSize(v[9]) || v[10])flags|=64;
        if((v[11]&0x3000)!=0x2000)flags|=128;
        if(v[7] || v[8])flags|=256;
        if(v[2])flags|=512;
        if(v[0]&0x3f8)flags|=1024;
    }
};
}
