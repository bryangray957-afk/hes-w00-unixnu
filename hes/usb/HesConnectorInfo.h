// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <stdint.h>
// Read-only connection facts. No serials, EDID, addresses, or transfer data.
// Speeds: DWC3 DSTS.CONNECTSPD+1 (zero for no connection), xHCI PORTSC
// CCS/PED/speed fields. Neither describes file or application throughput.
typedef struct {
    uint32_t version,session,alt,device,host,tree,port1,port2;
    uint32_t width,height,millihertz,lanes,latched;
    // Phase 1 CONNECT_DONE, 2 addressed, 3 configured, 4 bulk selected.
    // result is ~0 while the role worker is alive, ~1 before it starts.
    uint32_t phase,result;
    // PAN subscribed/exhausted/error, UCSI version/status, compact response,
    // pin-derived lane assignment, any PAN. displayStep is scoped to session.
    uint32_t flags,displayStep;
} HesConnectorInfo;
#define HES_CONNECTOR_PROPERTY "HESConnectorInfo"
// Independent of the v3 live view. One terminal snapshot is immutable
// across cable changes. No register addresses or accessory identity.
typedef struct {
    uint32_t result,cause,start,display,reset,checks,previous,next;
} HesUsbStop;
#define HES_USB_STOP_PROPERTY "HESUSBStop"
#ifdef __cplusplus
static_assert(sizeof(HesUsbStop)==32,"HES stop ABI");
static_assert(sizeof(HesConnectorInfo)==68,"HES connector ABI");
namespace hesusb {
// A first enumeration can finish before UCSI has identified the cable.
// Bind that result once as UCSI catches up. Never promote a speed to a
// second session or use an OTG/monitor status as a device speed.
struct ObservedDevice {
    uint64_t link=0;
    void post(unsigned state,unsigned speed){
        __atomic_store_n(&link,speed?(uint64_t(state)<<32)|speed:0,__ATOMIC_RELEASE);
    }
    bool fill(HesConnectorInfo &s){
        uint64_t old=__atomic_load_n(&link,__ATOMIC_ACQUIRE);
        if(!old)return true;
        const unsigned role=s.session&7;
        if(role==1 || role>=4){
            return __atomic_compare_exchange_n(&link,&old,0ull,false,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE);
        }
        const unsigned saved=unsigned(old>>32);
        const unsigned code=unsigned(old);
        if(saved!=s.session){
            const bool first=saved==0 && (role==2 || role==3);
            const uint64_t next=first?(uint64_t(s.session)<<32)|code:0;
            if(!__atomic_compare_exchange_n(&link,&old,next,false,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE))return false;
            if(!first)return true;
        }
        s.device=code&255u;
        s.phase=code>>8;
        return true;
    }
};
// One xHCI observer. Reject the entire tree during a cable change or
// while speed and class counts are being updated.
struct ObservedHost {
    uint32_t change=0,current=0,counts=0,ports=0;
    void post(unsigned session,unsigned tree,unsigned a,unsigned b){
        __atomic_add_fetch(&change,1u,__ATOMIC_SEQ_CST);
        __atomic_store_n(&current,session,__ATOMIC_SEQ_CST);
        __atomic_store_n(&counts,tree,__ATOMIC_SEQ_CST);
        __atomic_store_n(&ports,(a&0x3c03u)|((b&0x3c03u)<<16),__ATOMIC_SEQ_CST);
        __atomic_add_fetch(&change,1u,__ATOMIC_SEQ_CST);
    }
    bool fill(HesConnectorInfo &s)const{
        const auto prior=__atomic_load_n(&change,__ATOMIC_SEQ_CST);
        if(prior&1)return false;
        if((s.session&7)==4 && s.session==__atomic_load_n(&current,__ATOMIC_SEQ_CST)){
            const auto speed=__atomic_load_n(&ports,__ATOMIC_SEQ_CST);
            s.host=1;
            s.tree=__atomic_load_n(&counts,__ATOMIC_SEQ_CST);
            s.port1=speed&65535u;
            s.port2=speed>>16;
        }
        return prior==__atomic_load_n(&change,__ATOMIC_SEQ_CST);
    }
};
}
#endif
