// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <stdint.h>
namespace hesusb {
// HES-W00 .117 msm_drm::dp_aux_configure_wcd_switch, wcd_usbss_i2c::
// wcd_usbss_switch_update(1|2,1), wcd_usbss_display_port_switch_update.
// WCD939x is also carrying USB2 on the dock. Journal only owned bits,
// including attempted transfers whose acknowledgement never arrived.
// The USB and DP workers keep separate journals. When DP shares a dock
// with USB, its undo must restore the *active host's* pull/standby state.
struct WcdFields {
    struct Edit {uint16_t reg;uint8_t mask,before;};
    static constexpr unsigned limit=12;
    Edit undo[limit]{};
    unsigned count=0;
    unsigned reason=0,faultReg=0;
    bool reject(unsigned why,unsigned reg){
        if(!reason){reason=why;faultReg=reg;}
        return false;
    }
    uint8_t original=0,page=0;
    bool restorePage=false;
    bool pending() const {return count || restorePage;}
    template<class Wire> bool start(Wire &w){
        if(!w.get(0,page) || page>4)return reject(1,0);
        if(!restorePage)original=page;
        return true;
    }
    template<class Wire> bool select(Wire &w,unsigned p){
        if(page==p)return true;
        page=255;restorePage=true;
        if(!w.put(0,uint8_t(p)) || !w.get(0,page) || page!=p){page=255;return reject(2,0);}
        restorePage=page!=original;
        return true;
    }
    template<class Wire> bool finish(Wire &w){
        if(!select(w,original))return false;
        restorePage=false;
        return true;
    }
    template<class Wire> bool read(Wire &w,unsigned r,uint8_t &v){
        // 0x080 can legitimately become 0xff by ORing in 0xe0. The
        // transport checks ACK. Page, switch and MG status are checked
        // separately and must still reject an unresponsive codec.
        return (select(w,r>>8) && w.get(uint8_t(r),v) && (v!=255 || r==0x080)) || reject(3,r);
    }
    template<class Wire> bool change(Wire &w,uint16_t reg,uint8_t bits,uint8_t desired,bool record=true){
        uint8_t before;
        if(!read(w,reg,before))return false;
        const uint8_t after=uint8_t((before&~bits)|(desired&bits));
        if(after==before)return true;
        if(record){
            if(count==limit)return reject(4,reg);
            undo[count++]={reg,bits,before};
        }
        const bool sent=w.put(uint8_t(reg),after);
        // .117 waits for standby exit before the next transaction.
        // A lost ACK can also mean the write took effect.
        if(reg==0x419 && !(after&0x10))w.pause(10000);
        if(reg==0x403 && (bits&0x60) && !(after&0x60))w.pause(35);
        uint8_t back;
        if(!sent || !read(w,reg,back) || ((after^back)&bits))return reject(5,reg);
        return true;
    }
    template<class Wire> bool restore(Wire &w){
        // Stop on the first failed undo. Never reroute a live SBU pair.
        while(count){
            const Edit &e=undo[count-1];
            if(!change(w,e.reg,e.mask,e.before,false))return false;
            --count;
        }
        return true;
    }
    // HES-W00 .117 switch_update(...,1) executes pd_pu_enable and
    // standby_control_locked before dispatching to either path. This
    // board has wcd-usb-sbu-compliance. USB alone must leave SBU alone.
    template<class Wire> bool wake(Wire &w){
        return change(w,0x002,0x20,0) && change(w,0x02c,0x20,0) &&
               change(w,0x01f,1,1) && change(w,0x022,1,1) &&
               change(w,0x419,0x10,0);
    }
};
struct WcdAux : WcdFields {
    template<class Wire> bool enable(Wire &w,bool reverse){
        uint8_t sw=0,sel=0;
        if(!read(w,0x403,sw) || !(sw&0x80))return reject(6,0x403);
        if(!read(w,0x404,sel))return false;
        // Refuse an audio accessory or non-USB routing of D+/D-.
        if(sw&3)return reject(7,0x403);
        if((sw&0x18) && ((sw&0x18)!=0x18 || (sel&0x3c)!=0x14))return reject(8,0x404);
        // wcd-usb-sbu-compliance on this board keeps both SBU pulls low.
        if(!change(w,0x025,1,0) || !change(w,0x029,1,0) ||
           !wake(w) || !change(w,0x081,7,1) ||
           !change(w,0x080,0xe0,0xe0) || !change(w,0x403,0x60,0) ||
           !change(w,0x404,0xc0,reverse?0x80:0x40) || !change(w,0x403,0x60,0x60))
            return false;
        // .117 checks the actual MG1/MG2 routing at 0x407, not just SELECT0.
        for(unsigned retry=0;retry<5;retry++){
            uint8_t status;
            if(!read(w,0x407,status))return false;
            if((status&0xcc)==(reverse?0x84:0x48))return true;
            w.pause(40);
        }
        return reject(9,0x407);
    }
    template<class Wire> bool apply(Wire &w,bool on,bool reverse){
        reason=faultReg=0;
        if(!on && !pending())return true;
        if(on && pending())return reject(10,0);
        if(!start(w))return false;
        bool ok=on?enable(w,reverse):restore(w);
        if(!ok && on)(void)restore(w);
        return finish(w) && ok;
    }
};
}
