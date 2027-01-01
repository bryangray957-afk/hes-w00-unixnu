// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include "command163.h"
namespace hesusb {
// A USB bus reset during initial SS enumeration is not a Type-C detach.
// Mirror dwc3_gadget_reset_interrupt: leave an idle SETUP in place, reset
// the device address, and modify MPS on CONNECT_DONE. The initial command
// and its TRB remain owned by this same CB3 lease throughout.
class SetupReset {
    unsigned resets=0;
    bool posted=false;
    static bool completedAfterConnect(const volatile uint32_t *ring,unsigned pos,unsigned left){
        if(!ring || left<2 || left>1023)return false;
        return (ring[pos&1023]&0xfffu)==0x201u &&
               (ring[(pos+1)&1023]&0x13ffu)==0x40u;
    }
public:
    unsigned count()const{return resets;}
    template<class IO> bool prepare(IO &io,Command163 &queue,unsigned requested){
        if(!requested)return true;
        if(requested!=5 || posted || !io.current() || io.d[456]!=3)return false;
        posted=queue.connect(io);
        return posted;
    }
    template<class IO> bool connect(IO &io,Command163 &queue){
        if(!posted)return queue.connect(io);
        // A first SETUP can complete before CPU service of CONNECT_DONE.
        // queue.event will still require its ordered XferComplete and HWO=0.
        return io.current() && queue.error==Command163::ok;
    }
    template<class IO> bool retain(IO &io,Command163 &queue,const Control160 &ctrl,
            unsigned event,bool configured,const volatile uint32_t *ring,
            unsigned pos,unsigned left){
        if(!posted || (event&0xfffu)!=0x101u || configured || ctrl.config ||
           ctrl.pending!=Control160::none || resets>=8 || !io.current())return false;
#ifdef HES_USB_BULK
        if(ctrl.bulk.alt || ctrl.bulk.pending!=BulkControl::none ||
           ctrl.bulk.halted || (io.transfer.bulk[0].ctrl&1) ||
           (io.transfer.bulk[1].ctrl&1))return false;
#endif
        // DALEPENA and both DEPCMDs must agree with the software lease.
        // A disabled EP0 or an enabled data EP requires normal teardown.
        const auto cfg=io.d[448];
        if((cfg&7)!=5 || io.d[456]!=3 || ((io.d[515]|io.d[519])&0x400u) ||
           ((cfg&0x3f8u) && (cfg&0x3f8u)!=(ctrl.address<<3)) ||
           !queue.retainedSetup(io.transfer,completedAfterConnect(ring,pos,left)) ||
           !io.current())return false;
        if(cfg&0x3f8u){
            io.d[448]=cfg&~0x3f8u;
            io.sync();
            if(!io.current() || io.d[448]!=(cfg&~0x3f8u))return false;
        }
        ++resets;
        return true;
    }
};
}
