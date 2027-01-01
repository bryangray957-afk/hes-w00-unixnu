#pragma once
#include "preflight172.h"
#include "../ufs/routes.h"
#ifdef HES_USB_DUAL_ROLE
#include "stock243.h"
#endif
namespace hesusb {
// D172 halted device profile only. Only probe while halted, with endpoints disabled and no USB route. Never access inherited memory.
struct Reset178 {
    // Fastboot can leave an endpoint command latched on EP1 OUT/IN
    // (physical 2/3). Never write DEPCMD or infer a TRB from its contents.
    struct BootBulk {
        uint32_t out,in;
        bool valid()const{return out!=~0u && in!=~0u;}
        bool busy()const{return (out|in)&0x400u;}
        bool matches(volatile uint32_t *d)const{return d[523]==out && d[527]==in;}
        static BootBulk read(volatile uint32_t *d){return {d[523],d[527]};}
    };
    unsigned stage=0, probe=0;
    uint32_t sizeRead=~0u, sizeRestore=~0u;
    uint32_t observed=0, restored=~0u;
    bool cleared=false;
#ifdef HES_USB_DUAL_ROLE
    Stock243 *boot=nullptr;
    unsigned repeater=0;
    bool issued=false;
#endif
    uint32_t mask=0, firstBad=0, ctlRaw=0, statusRaw=0, phase=0;
    void check(unsigned bit, uint32_t value, uint32_t expected=0){
        if(value==expected)return;
        if(!mask)firstBad=value;
        mask|=1u<<bit;
    }
    template<class Sync,class Sleep>
    void run(Preflight172 &usb,volatile uint32_t *d,volatile uint32_t *gr,
             volatile uint32_t *cb,Sync sync,Sleep sleep,uint32_t bus=0,
             const BootBulk *bulk=nullptr){
        const auto initial=usb.flags;
        if(!d || !gr || !cb)return;
        if(bulk){
            if(bus || !bulk->valid() || (!bulk->busy() && initial!=0x110) || !bulk->matches(d) ||
               (initial!=0 && initial!=0x100 && initial!=0x110))return;
#ifdef HES_USB_DUAL_ROLE
            if(!boot || boot->d!=d || boot->parked || boot->comboOwned || boot->phySuspended)return;
#endif
        }else if(bus ? (bus!=0xa0000000u || initial!=0) : (initial!=0x110 && initial!=0x100))return;
        stage=1;
        bool clocked=false;
        hesufs::Inventory inv{};
        auto safe=[&](bool record){
            sync();
            auto r=inv.inspect([&](unsigned off){return gr[off/4];},record);
            ++phase;
            check(0,r.errors); check(1,r.changed); check(2,r.usbMatches);
            check(3,r.ufsMatches,1); check(4,r.ufsRoute); check(5,r.bankZero,1);
            check(6,gr[515],0x40); check(7,gr[771],0x20003);
            check(8,cb[0],0xe0); check(9,cb[22],0x400);
            check(10,d[72],0x33313130); check(11,d[68],clocked?0x102005:0x102004);
            if(bulk){
                check(21,cb[8]|cb[9]|cb[10]|cb[11]);
                check(22,d[450]);
                check(23,(d[128]|d[176])&0x80000000u);
#ifdef HES_USB_DUAL_ROLE
                if(clocked)check(24,!boot->parked || !boot->powered() || !boot->refsOn() ||
                    (boot->q[0x808/4]&0x109u)!=(boot->ss?0u:9u) ||
                    (boot->q[0x810/4]&0x10100000u)!=0x10000000u);
#endif
            }
            for(unsigned i=0;i<116;i++)
                if((inv.match[i]>>31) && (inv.route[i]&0x300ff)==3){
                    check(12,i+1);break;
                }
            if(mask){ctlRaw=d[449];statusRaw=d[451];}
            return !mask;
        };
        auto ready=[&](unsigned expected){
            check(13,usb.flags,expected);
            ctlRaw=d[449];statusRaw=d[451];
            // Linux DWC3_DCTL_NYET_THRES_MASK (bits 23:20).
            // Accept only the two observed halted profiles, with stable readback.
            if(ctlRaw!=0 && ctlRaw!=0x00f00000u)check(14,ctlRaw);
            else check(14,ctlRaw,usb.first[1]);
            if(clocked)check(15,Preflight172::clockStatus(statusRaw),1u<<22);
            else check(15,bus?statusRaw:Preflight172::stoppedStatus(statusRaw),0x420004);
            // The stock driver can leave INTMASK set on an empty ring.
            // Accept only the identical disabled size read in preflight.
            // The legacy explicit bus probe still requires an exact zero.
            const uint32_t disabled=bus?0:usb.first[9];
            if(!Preflight172::disabledSize(disabled))check(17,disabled);
            check(16,d[456]);check(17,d[258],disabled);check(18,d[259]);
            return !mask;
        };
        auto read=[&](unsigned off){
            const uint32_t word=d[off/4];
            // Once SPEED changes and the session is withdrawn, DSTS
            // follows the link. Preserve DEVCTRLHLT and all upper bits.
            return clocked && off==0x70c ? Preflight172::clockStatus(word) : word;
        };
        if(!safe(true))return;
        usb.sample(read,false);
        if(!safe(false) || !ready(initial))return;
        if(bus){
            // No route or RUN_STOP. INTMASK suppresses interrupts only.
            probe=1;
            if(d[256] || d[257])return;
            d[256]=bus;
            sync();
            observed=d[256];
            if(observed!=bus)return;
            probe=2;
            if(!safe(false) || !ready(0) || d[257] || d[256]!=bus)return;
            // DWC3 GEVNTSIZ0: INTMASK and one page. Never acknowledge events.
            constexpr uint32_t size=0x80001000u;
            probe=5;
            d[258]=size;
            sync();
            sizeRead=d[258];
            const auto count=d[259];
            if(d[449]!=ctlRaw || d[451]!=0x420004 || d[456] ||
               d[256]!=bus || d[257] || d[258]!=sizeRead)return;
            d[258]=0;
            sync();
            sizeRestore=d[258];
            if(sizeRestore)return;
            probe=6;
            if(!safe(false) || !ready(0) || d[256]!=bus || d[257])return;
            d[256]=0;
            sync();
            restored=d[256];
            check(19,sizeRead,size);
            check(20,count);
            if(restored)return;
            probe=3;
            sleep(2);
            if(!safe(false))return;
            usb.sample(read,false);
            if(!ready(0))return;
            stage=6;
            probe=4;
            return;
        }
        auto detach=[&](){
            stage=4;
            if(!safe(false))return;
            usb.sample(read,false);
            if(!ready(0x100))return;
            d[256]=0;
            d[257]=0;
            sync();
            Preflight172 verify{};
            verify.sample(read,true);
            sleep(2);
            if(!safe(false))return;
            verify.sample(read,false);
            usb=verify;
            cleared=!verify.flags;
            stage=cleared?6:5;
        };
        if(initial==0x100 && !bulk){detach();return;}
        if(bulk){
            // The SID is still blocked. Recheck the stable, disabled
            // queue and the exact two commands immediately before CSFTRST.
            usb.sample(read,false);
            if(!ready(initial) || !bulk->matches(d) || gr[515]!=0x40 ||
               gr[771]!=0x20003 || cb[0]!=0xe0 || cb[22]!=0x400)return;
#ifdef HES_USB_DUAL_ROLE
            // GUNeI2 E6111200: DCTL.CSFTRST was issued with a stopped
            // PIPE and before UsbConfigDxe had selected UTMI. Clock the
            // halted controller first. A command may complete on its own
            // as the clock returns, but may never be replaced or rearmed.
            uint32_t commands[]={usb.first[5],usb.first[6],bulk->out,bulk->in};
            unsigned why=0;
            auto held=[&](){
                sync();
                // Keep a reason for the very observation that stopped
                // the handoff. Do not re-read a lost or gated controller.
                why=0x901;
                if(!boot->powered())return false;
                why=0x902;
                if(gr[515]!=0x40 || gr[771]!=0x20003 || cb[0]!=0xe0 ||
                   cb[22]!=0x400 || (cb[8]|cb[9]|cb[10]|cb[11]))return false;
                why=0x903;
                if(d[449]!=usb.first[1])return false;
                why=0x904;
                if(Preflight172::clockStatus(d[451])!=(1u<<22))return false;
                why=0x905;
                if(d[450] || d[456])return false;
                why=0x906;
                if(d[256]!=usb.first[7] || d[257]!=usb.first[8] ||
                   d[258]!=usb.first[9] || d[259])return false;
                why=0x907;
                if((d[128]&0x80000040u) || (d[176]&0x80020000u))return false;
                why=0x908;
                if((d[68]&~1u)!=0x102004 || (d[448]&~7u)!=(usb.first[0]&~7u) ||
                   (boot->q[0x810/4]&0x10100000u)!=0x10000000u)return false;
                for(unsigned ep=0;ep<4;ep++){
                    unsigned now=d[515+4*ep];
                    if(now==commands[ep])continue;
                    why=0x910+ep;
                    if(!(commands[ep]&0x400u) || (now&0x400u))return false;
                    commands[ep]=now;
                }
                why=0;
                return true;
            };
            stage=8;
            if(!boot->startStopped(repeater,true,held,why))return;
            clocked=true;
            stage=9;
            if(!safe(false) || !held())return;
            sleep(2);
            if(!safe(false) || !held() || !boot->laneReady())return;
            Preflight172 primed{};
            primed.sample(read,true);sync();primed.sample(read,false);
            if(!held() || (primed.flags&~initial) ||
               (primed.flags&0x100)!=(initial&0x100))return;
            usb=primed;
            if(!ready(primed.flags) || !safe(false) || !held())return;
            if(!((commands[0]|commands[1]|commands[2]|commands[3])&0x400u)){
                if(usb.flags==0x100)detach();
                else if(!usb.flags)stage=6;
                return;
            }
            issued=true;
#endif
        }
        stage=2;
        d[449]=(ctlRaw&~(15u<<5)) | (1u<<30);
        sync();
        // UsbfnDwc3Dxe a7ec: 500 ms bound. Sleep between reads instead
        // of polling the bus every 10 us. Never reissue a timed-out reset.
        for(unsigned i=0;i<(clocked?25u:10u);i++){
            sleep(20);sync();
            auto ctl=d[449];
            if(ctl&0x80000000u){stage=3;return;}
            if(ctl&(1u<<30))continue;
            stage=4;
            sleep(50);
            if(!safe(false))return;
            if(bulk){
                auto final=BootBulk::read(d);
                if(!final.valid() || final.busy()){stage=7;return;}
            }
            Preflight172 after{};
            after.sample(read,true);
            sleep(2);
            if(!safe(false))return;
            after.sample(read,false);
            if(bulk){
                auto final=BootBulk::read(d);
                if(!final.valid() || final.busy()){stage=7;return;}
            }
            usb=after;
            stage=after.flags?5:6;
            if(after.flags==0x100)detach();
            return;
        }
    }
};
}
