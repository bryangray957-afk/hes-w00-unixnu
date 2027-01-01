// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include "HesBulkAbi.h"
namespace hesusb {
// EP0 owns all state changes. GET requests never commit an alternate
// setting or a halt, and a superseding SETUP cancels the pending change.
struct BulkControl {
    bool offered=false;
    unsigned alt=0,halted=0,revision=0;
    enum Pending { none,select,halt,resume } pending=none,committed=none;
    unsigned value=0,mask=0;
    static constexpr unsigned packet(unsigned speed){
        return speed>=4?1024:speed==0?512:64;
    }
    void reset(){
        alt=halted=value=mask=0;committed=pending=none;++revision;
    }
    void status(bool ok){
        if(ok && pending!=none){
            committed=pending;mask=value;
            if(pending==select){alt=value;halted=0;}
            else if(pending==halt)halted|=value;
            else halted&=~value;
            ++revision;
        }
        pending=none;
    }
    template<class Send> bool descriptor(unsigned req,unsigned v,unsigned index,unsigned speed,Send send)const{
        if(!offered || index || req!=0x8006 || (v!=0x200 && v!=0x700))return false;
        const bool ss=speed>=4;
        if(ss && v==0x700)return false;
        const unsigned mps=packet(v==0x700?!speed:speed);
        // Alternate zero preserves the sideband-only interface. One burst
        // packet on SS until the HES FIFO depth has been measured.
        uint8_t cfg[]={
            9,2,0,0,1,1,0,0x80,uint8_t(ss?12:50),
            9,4,0,0,0,255,0,0,0,
            9,4,0,HES_BULK_ALT,2,255,HES_BULK_SUBCLASS,HES_BULK_PROTOCOL,0,
            7,5,HES_BULK_OUT,2,uint8_t(mps),uint8_t(mps>>8),0,
            6,48,0,0,0,0,
            7,5,HES_BULK_IN,2,uint8_t(mps),uint8_t(mps>>8),0,
            6,48,0,0,0,0
        };
        static_assert(sizeof cfg==53);
        cfg[1]=uint8_t(v>>8);
        cfg[2]=ss?53:41;
        if(!ss)for(unsigned i=0;i<7;i++)cfg[34+i]=cfg[40+i];
        send(cfg,cfg[2]);return true;
    }
    template<class Send>
    bool setup(unsigned req,unsigned v,unsigned index,unsigned n,bool configured,Send send){
        pending=none;
        if(!offered || !configured)return false;
        if(req==0x810a && !index && !v && n==1){
            uint8_t response=uint8_t(alt);send(&response,1);return true;
        }
        if(req==0x010b && !index && v<=HES_BULK_ALT && !n){
            value=v;pending=select;return true;
        }
        const unsigned bit=index==HES_BULK_OUT?1:index==HES_BULK_IN?2:0;
        if(v || (bit?!alt:(index!=0 && index!=0x80)))return false;
        if(req==0x8200 && n==2){
            const uint8_t response[2]={uint8_t(!!(halted&bit)),0};
            send(response,sizeof response);return true;
        }
        if(!bit || n || (req!=0x0201 && req!=0x0203))return false;
        value=bit;pending=req==0x0203?halt:resume;return true;
    }
};
}
