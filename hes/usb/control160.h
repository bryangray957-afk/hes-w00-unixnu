#pragma once
#include <stdint.h>
#ifdef HES_USB_FASTBOOT
#include "fastboot.h"
#endif
#include "../display/report154.h"
#ifdef HES_USB_BULK
#include "HesBulkControl.h"
#endif
#ifdef HES_USB_SSH
extern "C" void hes_ssh_exchange(const unsigned char *,unsigned char *);
extern "C" void hes_ssh_close();
#endif
namespace hesusb {
// USB 2 and HES SuperSpeed, EP0. Controller glue must cancel stale
// transfers on SETUP and call complete only for the matching status stage.
struct Control160 {
    enum Action { stall, data, status, receive };
#ifdef HES_USB_DUAL_ROLE
#ifdef HES_USB_BULK
    BulkControl bulk{};
#endif
    unsigned speed=0,lastStandard=0;
    bool super() const {return speed==4 || speed==5;}
    bool negotiate(unsigned s){
        if(s!=0 && s!=1 && s!=4 && s!=5)return false;
        speed=s;
        return true;
    }
#endif
    struct Reply { Action action=stall; uint8_t bytes[96]{}; unsigned size=0; };
    unsigned address=0, config=0;
    enum Pending { none, setAddress, setConfig } pending=none;
    unsigned value=0;
#ifdef HES_USB_FASTBOOT
    Fastboot fastboot;
#endif
    void reset(){
        address=config=value=0; pending=none;
#ifdef HES_USB_DUAL_ROLE
        speed=lastStandard=0;
#endif
#ifdef HES_USB_BULK
        bulk.reset();
#endif
#ifdef HES_USB_FASTBOOT
        fastboot.reset();
#endif
    }
    void complete(bool ok){
        if(ok && pending==setAddress)address=value;
        if(ok && pending==setConfig)config=value;
#ifdef HES_USB_BULK
        if(ok && pending==setConfig)bulk.reset();
        else bulk.status(ok);
#endif
#ifdef HES_USB_FASTBOOT
        if (pending==setConfig) fastboot.reset();
        fastboot.finish(ok);
#endif
        pending=none;
    }
    Reply setup(const uint8_t *s,unsigned len,uint16_t vid,uint16_t pid,const Report154 *report){
        pending=none;
        Reply r{};
#ifdef HES_USB_BULK
        bulk.status(false);
#endif
#ifdef HES_USB_FASTBOOT
        if (fastboot.inFlight || !s || len!=8 || s[0]!=0xc0 || s[1]<0x70 ||
            s[1]>0x79 || s[6]!=96 || s[7] || !config || !vid || vid==65535)
            fastboot.reset();
#endif
        if(!s || len!=8 || !vid || vid==65535)return r;
        unsigned req=s[0]*256u+s[1], v=s[2]+256u*s[3], n=s[6]+256u*s[7];
#ifdef HES_USB_DUAL_ROLE
        // Never log a vendor request, address, payload, or descriptor bytes.
        if(!(s[0]&0x60))lastStandard=(req<<8)|(req==0x8006?(v>>8):0u);
#endif
#ifdef HES_USB_SSH
        if(config && s[0]==0xc0 && s[1]>=0x60 && s[1]<=0x66 && n==96){
            hes_ssh_exchange(s,r.bytes);
            r.size=96;r.action=data;return r;
        }
#endif
#ifdef HES_USB_FASTBOOT
        if(config && s[0]==0xc0 && s[1]>=0x70 && s[1]<=0x79 && n==96){
            fastboot.exchange(s,r.bytes,hes_usb_fb_key);
            r.size=96;r.action=data;return r;
        }
#endif
        auto send=[&](const uint8_t *p,unsigned count){
            if(!n || count>sizeof(r.bytes))return;
            r.size=n<count?n:count;
            for(unsigned i=0;i<r.size;i++)r.bytes[i]=p[i];
            r.action=data;
        };
#ifdef HES_USB_BULK
        const unsigned index=s[4]+256u*s[5];
        if(bulk.descriptor(req,v,index,speed,send))return r;
        if(bulk.setup(req,v,index,n,config!=0,send)){
            if(bulk.pending!=BulkControl::none)r.action=status;
            return r;
        }
#endif
        if(s[4] || s[5])return r;
        const uint8_t dev[]={18,1,0,2,0,0,0,64,uint8_t(vid),uint8_t(vid>>8),
            uint8_t(pid),uint8_t(pid>>8),0,1,0,0,0,1};
        const uint8_t cfg[]={9,2,18,0,1,1,0,0x80,50,9,4,0,0,0,255,0,0,0};
        const uint8_t qual[]={10,6,0,2,0,0,0,64,1,0};
        const uint8_t zero[]={0,0};
#ifdef HES_USB_DUAL_ROLE
        // When no bulk pool is available, EP0 still carries the 96-byte
        // sideband protocol. bMaxPacketSize0 is an exponent at SS.
        if(super()){
            if(req==0x8006 && v==0x100){
                send(dev,sizeof dev);
                r.bytes[2]=speed==5?0x10:0;
                r.bytes[3]=3;r.bytes[7]=9;
                return r;
            }
            if(req==0x8006 && v==0x200){
                send(cfg,sizeof cfg);r.bytes[8]=12;return r;
            }
            if(req==0x8006 && v==0xf00){
                // USB2 extension without LPM, FS/HS/SS, and one Gen2x1
                // symmetric RX/TX pair on the DWC_usb31 SSP path only.
                const uint8_t bos[]={
                    5,15,uint8_t(speed==5?42:22),0,uint8_t(speed==5?3:2),
                    7,16,2,0,0,0,0,
                    10,16,3,0,14,0,1,10,0xff,7,
                    20,16,10,0,1,0,0,0,0,0x11,0,0,
                    0x30,0x40,10,0,0xb0,0x40,10,0
                };
                static_assert(sizeof bos==42);
                send(bos,bos[2]);return r;
            }
            if(req==0x8006 && (v==0x600 || v==0x700))return r;
            // HES disables U1 and U2 entry. Accept SET_SEL so a host can
            // furnish exit latencies without enabling either link state.
            if(req==0x30 && !v && n==6 && address){
                r.action=receive;r.size=6;return r;
            }
            if(req==0x31 && !n){r.action=status;return r;}
            if(req==1 && config && !n && (v==48 || v==49)){
                r.action=status;return r;
            }
        }
#endif
        if(req==0x8006 && v==0x100)send(dev,sizeof(dev));
        else if(req==0x8006 && (v==0x200 || v==0x700)){
            send(cfg,sizeof(cfg));
            if(r.size>=2)r.bytes[1]=uint8_t(v>>8);
        }else if(req==0x8006 && v==0x600)send(qual,sizeof(qual));
        else if(req==5 && !config && v<128 && !n)pending=setAddress;
        else if(req==9 && address && v<=1 && !n)pending=setConfig;
        else if(req==0x8008 && address && !v && n==1){
            send(zero,1); r.bytes[0]=uint8_t(config);
        }else if(((req==0x8000 && address) || (req==0x8100 && config)) && !v && n==2)send(zero,2);
        else if(req==0x810a && config && !v && n==1)send(zero,1);
        else if(req==0x010b && config && !v && !n)r.action=status;
        else if(req==0xc05a && config && v==0x4845 && n==96 && report)
            send(reinterpret_cast<const uint8_t*>(report->text),96);
        if(pending!=none){value=v;r.action=status;}
        return r;
    }
};
}
