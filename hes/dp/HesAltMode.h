// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include "../usb/HesTypeC.h"
namespace hesdp {
// HES .117 altmode-glink: __altmode_send_data, altmode_callback and
// msm_drm::dp_altmode_notify. One connector. PAN is a notification
// subscription. Firmware alone makes the PD contract and selects the mux.
struct Alt {
    static constexpr unsigned owner=0x800c,command=0x15,notice=0x16,display=0xff01;
    static constexpr unsigned enable=0x10,ack=0x11;
    static constexpr unsigned reverse=1u<<8,hpd=1u<<9,pulse=1u<<10;
    uint8_t packet[24];
    unsigned bytes,inflight,pending,tries,errors,events,mode;
    unsigned notices,derived;
    uint64_t deadline,due;
    bool subscribed;
    static unsigned pin(unsigned v){return v&63u;}
    static unsigned mux(unsigned v){return (v>>6)&3;}
    static unsigned lanes(unsigned v){return mux(v)==2?4:mux(v)==3?2:0;}
    static bool connected(unsigned v){return lanes(v) && (v&hpd);}
    static bool flipped(unsigned v){return v&reverse;}
    static bool irq(unsigned v){return v&pulse;}
    static unsigned route(unsigned v){return v&0x1ff;}
    static unsigned pinMux(unsigned p){
        return p==3 || p==5?2u:p==4 || p==6?3u:0u;
    }
    static bool valid(unsigned m,unsigned p){return m>=2 && m==pinMux(p);}
    // Full sideband state occupies one word including a monotonically
    // changing pulse identity. HPD IRQ is never a reason to reset USB.
    void clear(){mode=0;}
    void reset(){
        clear();
        pending=inflight=bytes=tries=0;
        subscribed=false;deadline=due=0;
    }
    bool busy() const {return bytes || inflight || pending;}
    void tick(uint64_t now){
        if(inflight && now>=deadline){
            ++errors;inflight=0;
            // No replay of an ACK that firmware may already have consumed.
            due=now+200;
        }
        if(inflight || bytes || (!pending && (subscribed || tries>=4 || now<due)))return;
        __builtin_memset(packet,0,sizeof packet);
        ucsi_put32(packet,owner);ucsi_put32(packet+4,1);
        ucsi_put32(packet+8,command);ucsi_put32(packet+12,pending?ack:enable);
        // Port byte at +16 is zero, just like the single DT endpoint.
        bytes=sizeof packet;
    }
    void sent(uint64_t now){
        if(bytes!=sizeof packet || inflight)return;
        inflight=ucsi_get32(packet+12);
        if(inflight==enable)++tries;
        else if(pending)--pending;
        bytes=0;deadline=now+1000;
    }
    bool receive(const uint8_t *p,unsigned n){
        if(!p || n<12 || ucsi_get32(p)!=owner)return false;
        const unsigned raw=ucsi_get32(p+8),op=raw&255u;
        if(op==command){
            // .117 treats 0x15 as a completion. Only a local command
            // can be completed here. It never asserts presence of a sink.
            if(!inflight || ucsi_get32(p+4)!=1 || (n!=12 && n!=16 && n!=24)){
                ++errors;return true;
            }
            if(inflight==enable)subscribed=true;
            inflight=0;return true;
        }
        if(op!=notice || n!=32 || p[12]!=0){++errors;return true;}
        // Complete all well-formed port-0 notifications, including non-DP
        // SVIDs. A dock's next USB/PD indication must not clear live HPD.
        if(pending<32)++pending;else ++errors;
        ++notices;
        const unsigned orientation=p[13],v=p[20],assign=v&63u;
        unsigned m=p[14];
        if(orientation==2){clear();return true;}
        if((raw>>16)!=display){
            if(!m)clear();
            return true;
        }
        // HES .117 msm_drm::dp_altmode_notify uses payload[8], not the
        // presence of a separate mux code, for the two/four lane choice.
        // Accept only a DP SVID, valid orientation, HPD high and C..F.
        // Do not overwrite an explicit conflicting DP/USB+DP route.
        if(m<2 && (v&64) && orientation<2 && pinMux(assign)){
            m=pinMux(assign);++derived;
        }
        if(!m){clear();return true;}
        if(orientation>1 || !valid(m,assign)){
            clear();++errors;return true;
        }
        const unsigned next=assign|(m<<6)|(orientation?reverse:0u)|((v&64)?hpd:0u);
        const bool hasIrq=(v&0xc0)==0xc0;
        if(!hasIrq && (mode&0x3ff)==next)return true;
        ++events;
        mode=next|(hasIrq?pulse:0u)|((events&0x1fffffu)<<11);
        return true;
    }
};
// Publish role + connector state with one atomic store. A physical
// unplug invalidates HPD even if the final AltMode packet was lost.
// A cable carrying only a display has no USB interface to enumerate.
struct Connector {
    unsigned previous,identity,serial;
    uint64_t snapshot(const hesusb::TypeC &cc,Alt &alt){
        using hesusb::Role;
        const bool changed=previous!=cc.state();
        // The PAN subscription is independent of UCSI. A status lease
        // expiring must revoke USB host ownership, but it is not HPD-low.
        // disconnectPort() resets both objects when GLINK goes down.
        if(changed && (cc.role==Role::Detached || cc.role==Role::Device))
            alt.clear();
        // A failed early subscription must not suppress every later plug.
        // Re-arm only on an actual attach and never retry a PAN_ACK.
        if(changed && cc.role!=Role::Detached && cc.role!=Role::Unknown &&
           !alt.subscribed && !alt.busy() && alt.tries>=4)alt.tries=0;
        // A verified PAN can be the only notification from a DP adapter.
        // Let it start DP alone while the initial status read is pending.
        // No host command, VBUS change, USB3 lease or data-role swap.
        const bool videoOnly=cc.role==Role::Unknown && Alt::connected(alt.mode);
        const unsigned dp=cc.role==Role::Host || cc.role==Role::PowerOnly || videoOnly?alt.mode:0;
        Role role=cc.role;
        if(dp && (role==Role::PowerOnly || videoOnly))role=Role::Display;
        // A pending DP-only attachment becoming PowerOnly on the first
        // UCSI response still describes the same sink and pin assignment.
        const Role before=hesusb::roleOf(previous);
        const bool caughtUp=role==Role::Display && identity && identity==Alt::route(dp) &&
            ((before==Role::Unknown && cc.role==Role::PowerOnly) ||
             (before==Role::PowerOnly && cc.role==Role::Unknown));
        if((changed && !caughtUp) || identity!=Alt::route(dp))++serial;
        previous=cc.state();
        identity=Alt::route(dp);
        return (uint64_t(dp)<<32)|uint32_t((serial<<3)|unsigned(role));
    }
};
}
