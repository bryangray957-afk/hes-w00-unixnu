// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <stdint.h>
namespace hesusb {
// HES .117 dwc3_otg_start_host -> wcd_usbss_switch_update(0,1) ->
// wcd_usbss_dpdm_switch_update(1,1). USB2 D+/D- and EQ only. Do not
// redirect DPDM from a charger, reset the codec or change SBU/audio muxes.
struct WcdSwitch {
    unsigned modified=0;
    uint8_t saved[2]{},originalPage=0;
    bool pageDirty=false,otherMux=false;
    bool pending()const{return modified || pageDirty;}
    static constexpr uint8_t reg(unsigned i){return i?0x15:3;}
    static constexpr uint8_t bits(unsigned i){return i?0x80:0x18;}
    template<class Bus> bool field(Bus &bus,unsigned i,uint8_t wanted){
        uint8_t before,after;
        if(!bus.get(reg(i),before) || before==255)return false;
        after=uint8_t((before&~bits(i))|(wanted&bits(i)));
        if(after==before)return true;
        return bus.put(reg(i),after) && bus.get(reg(i),before) && before==after;
    }
    template<class Bus> bool undo(Bus &bus){
        for(unsigned j=2;j;j--){
            unsigned i=j-1;
            if((modified&(1u<<i)) && field(bus,i,saved[i]))modified&=~(1u<<i);
        }
        return !modified;
    }
    template<class Bus> bool apply(Bus &bus,bool host){
        if(host && pending())return false;
        if(!host && !pending())return true;
        otherMux=false;
        uint8_t page=0;
        if(!bus.get(0,page) || page>4)return false;
        auto select=[&](uint8_t p){
            uint8_t v=255;
            return bus.put(0,p) && bus.get(0,v) && v==p;
        };
        // A timed-out write may still have reached WCD939x. Retain
        // the original page across a new GENI transaction on rollback.
        if(!pageDirty)originalPage=page;
        if(!host && !modified){
            if(page==originalPage || select(originalPage))pageDirty=false;
            return !pageDirty;
        }
        if(page!=4)pageDirty=true;
        bool ok=page==4 || select(4);
        if(!host){
            if(ok)ok=undo(bus);
        }else{
            uint8_t mux=0;
            ok=ok && bus.get(4,mux);
            otherMux=ok && (mux&0x3c)!=0x14;
            ok=ok && !otherMux && bus.get(3,saved[0]) && bus.get(0x15,saved[1]) &&
               saved[0]!=255 && saved[1]!=255;
            if(ok){
                for(unsigned i=0;i<2;i++){
                    if((saved[i]&bits(i))==bits(i))continue;
                    modified|=1u<<i;
                    if(!field(bus,i,bits(i))){
                        ok=false;
                        (void)undo(bus);
                        break;
                    }
                }
            }
        }
        if(pageDirty){
            if(!select(originalPage))return false;
            pageDirty=false;
        }
        return ok;
    }
};
}
