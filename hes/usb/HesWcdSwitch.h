// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include "HesWcdAux.h"
namespace hesusb {
// HES .117 dwc3_otg_start_host -> wcd_usbss_switch_update(0,1).
// The common pull and standby controls precede dpdm_switch_update(1,1).
// Never select the USB path over an audio or charger accessory.
struct WcdSwitch : WcdFields {
    bool otherMux=false;
    template<class Wire> bool enable(Wire &w){
        uint8_t sw,sel,eq;
        if(!read(w,0x403,sw) || !read(w,0x404,sel))return false;
        if(!(sw&0x80) || (sw&7)){
            otherMux=true;return reject(7,0x403);
        }
        if((sel&0x3c)!=0x14){
            otherMux=true;return reject(8,0x404);
        }
        if(!read(w,0x415,eq))return false;
        // 0xff is the transport's invalid-read sentinel at this address.
        // Decline a transition we could neither verify nor safely undo.
        if((eq&0x7f)==0x7f)return reject(5,0x415);
        return wake(w) && change(w,0x403,0x18,0x18) && change(w,0x415,0x80,0x80);
    }
    template<class Wire> bool apply(Wire &w,bool host){
        reason=faultReg=0;
        if(host && pending())return reject(10,0);
        if(!host && !pending())return true;
        otherMux=false;
        if(!start(w))return false;
        bool ok=host?enable(w):restore(w);
        if(!ok && host)(void)restore(w);
        return finish(w) && ok;
    }
};
}
