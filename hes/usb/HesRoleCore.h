// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include "HesQmp.h"
namespace hesusb {
// Role switch is serialized with the private EP0 session. No XHCI
// register reads until host PRTCAPDIR is visible and no device TRBs
// until the host controller has stopped, reset and left its SMMU bank.
struct RoleCore {
    using Page=volatile uint32_t *;
    Stock243 &b;
    Qmp &link;
    Page host,op=nullptr;
    // Host-only settings in GUCTL1, GUCTL and LLUCTL must not survive
    // a return to the Mac-facing SSP device controller.
    static constexpr unsigned hostMask=0x00030500u,ipg=7u<<21;
    static constexpr unsigned guctlSprs=1u<<17,gen1=1u<<10;
    uint32_t saved[9]{};
    unsigned g1Mask=0;
    bool changed=false,hostMode=false,resetHost=false,hostAdmitted=false;
    unsigned failure=0;
    bool fail(unsigned n){if(!failure)failure=n;return false;}
    enum HostFault : unsigned {
        HostStartBusy=0x101,HostStartDirty,HostStartError,
        HostResetCommand=0x111,HostResetReady,HostResetHalted,HostResetOwner,
        HostResetError
    };
    bool coreReady() const {
        return b.d && b.q && !b.lane.guard() && b.refsOn() &&
            (link.gcc[10]&0x80000001)==1 && (link.gcc[11]&0x80000001)==1 &&
            b.pipeReady(link.gcc[28]) &&
            (b.q[Qmp::select]&0x109)==(b.ss?0u:9u) &&
            b.d[72]==0x33313130 && b.d[80]==0x4020400a;
    }
    bool isHost() const {return hostMode && coreReady() && (b.d[68]&0x3000)==0x1000;}
    bool halted() const {
        if(!hostMode)return coreReady() && (b.d[68]&0x3000)==0x2000 &&
            !(b.d[449]&0xc0000000) && (b.d[451]&(1u<<22)) &&
            !(b.d[515]&0x400) && !(b.d[519]&0x400) && !b.d[450] && !b.d[456] &&
            !b.d[256] && !b.d[257] && Preflight172::disabledSize(b.d[258]) && !b.d[259];
        return op && isHost() && !(op[0]&3) && (op[1]&0x801)==1;
    }
    bool wait(Page reg,unsigned mask,unsigned wanted,unsigned ms){
        for(unsigned i=0;i<=ms;i++){
            b.sync();
            if(hostMode ? !isHost() : !coreReady())return false;
            unsigned v=*reg;
            if(v==~0u)return false;
            if((v&mask)==wanted)return true;
            if(i!=ms)b.waitUs(1000);
        }
        return false;
    }
    bool resetDevice(){
        if(!halted() || hostMode || !b.idle(true))return fail(1);
        b.d[449]=(b.d[449]&~(15u<<5))|(1u<<30);
        b.sync();
        if(!wait(b.d+449,1u<<30,0,200) || !b.finishReset())return fail(2);
        // A firmware-imposed Gen1 limit must not survive into an SSP
        // device connection either. Never touch this register on DP4.
        if(b.ss && (!b.link || !link.set(b,b.link+0x24/4,gen1,0)))return fail(20);
        return true;
    }
    bool resetPeripheral(){
        // H1yw8V E6080117: a new PIPE is not a change of USB role.
        // We still own a stopped peripheral. DWC_usb31 uses DCTL.CSFTRST
        // here, not the host handover's GCTL + USB2/USB3 PHY resets.
        // Recheck the parked controls before touching the device block.
        if(link.trained){
            if(!b.parked || !b.ss || !b.comboOwned || hostMode || changed ||
               !halted() || !b.idle(true) || !b.laneReady() ||
               (b.q[0x810/4]&0x10100000u)!=0x10000000u ||
               (b.q[Qmp::ssPresent]&(1u<<24)))return fail(22);
        }
        if(!resetDevice())return false;
        link.trained=false;
        return true;
    }
    bool startPeripheral(){
        // The bootloader's HS session predates the QMP link. Release
        // that indication before training, and reconnect only now.
        if(!halted() || hostMode || !b.parked || !b.laneReady() ||
           !link.set(b,b.d+176,0x08020000,0) ||
           !link.set(b,b.d+128,0x140,0) || !b.deviceSession(true) ||
           // .117 dwc3_otg_start_peripheral selects the device path
           // and disables the two unwanted low-power entry policies.
           !link.set(b,b.q+Qmp::select,2,2) || !link.set(b,b.d+71,1u<<8,0))
            return fail(21);
        b.waitUs(20000);
        return (halted() && b.laneReady()) || fail(21);
    }
    // During failed retirement the Apple service might still exist. Stop
    // the owned schedule only. Do not reset, recycle its rings, or detach
    // the context while a late callback could still be in that service.
    bool suspendSchedule(){
        if(!hostAdmitted || !op || !isHost())return false;
        uint32_t cmd=op[0];
        if(cmd==~0u || (cmd&2))return false;
        if(cmd&1){op[0]=cmd&~1u;b.sync();}
        return wait(op+1,1,1,100) && halted();
    }
    // After the DWC3 role reset the xHC must already be idle. Do not
    // program USBCMD or consume a bootloader's outstanding command here.
    // On 26C5035r AppleUSBXHCI's power-up path calls its own reset method.
    bool initialHost(){
        if(!op || !isHost() || !wait(op,2,0,500) || !wait(op+1,0x800,0,500))return fail(8);
        for(unsigned pass=0;pass<2;pass++){
            b.sync();
            if(!halted())return fail(HostStartBusy);
            if(op[1]&0x1004u)return fail(HostStartError); // HCE or HSE
            // CRCR (allow initial RCS), DCBAAP and CONFIG.MaxSlotsEn.
            // Never pass a running ring or old DMA root to a new driver.
            if((op[6]&~1u) || op[7] || op[12] || op[13] || (op[14]&255u))
                return fail(HostStartDirty);
        }
        // PRTCAPDIR alone is not ownership. A rejected initial snapshot
        // must not stop or reset a foreign schedule during unwinding.
        hostAdmitted=true;
        return true;
    }
    // A reset can already be in progress after synchronous termination.
    // Wait for that command without modifying USBCMD during HCRST/CNR.
    // The millisecond delays here sleep in the USB role worker.
    bool finishHostReset(){
        b.waitUs(1000);
        if(!isHost())return fail(HostResetOwner);
        if(!wait(op,2,0,500))return fail(isHost()?HostResetCommand:HostResetOwner);
        if(!wait(op+1,0x800u,0,500))return fail(isHost()?HostResetReady:HostResetOwner);
        if(!wait(op+1,1,1,100) || !halted())return fail(isHost()?HostResetHalted:HostResetOwner);
        if(op[1]&0x1004u)return fail(HostResetError);
        resetHost=true;
        return true;
    }
    bool halt(){
        if(!hostMode)return halted();
        if(!hostAdmitted || !op || !isHost())return fail(9);
        if(resetHost && halted())return true;
        uint32_t cmd=op[0];
        if(cmd==~0u)return fail(10);
        if(cmd&2)return finishHostReset();
        if(op[1]&0x800u){
            // CNR alone is not proof of an HCRST by the previous owner.
            if(!wait(op+1,0x800u,0,500))return fail(isHost()?HostResetReady:HostResetOwner);
            cmd=op[0];
            if(cmd==~0u || !isHost())return fail(HostResetOwner);
            if(cmd&2)return finishHostReset();
        }
        if(cmd&1){op[0]=cmd&~1u;b.sync();}
        if(!wait(op+1,1,1,100) || !halted())return fail(11);
        // Do not replay stale save/restore or interrupt-enable bits.
        op[0]=2u;b.sync();
        return finishHostReset();
    }
    // Sequence from BaldurUsb::applyCoreRole. This is DWC3 soft
    // reset only. No GCC/QMP or PMIC power writes while the connector
    // is changing roles. An HS/DP4 link uses UTMI and never asserts
    // the SuperSpeed PHY reset. Called before xHCI starts or after its
    // synchronous termination, with the previous DMA engine stopped.
    bool resetRole(){
        constexpr unsigned global=1u<<11,phy=1u<<31;
        Page d=b.d;
        if(!b.waitUs || !halted() || (d[68]&global) || (d[128]&phy) ||
           (d[176]&phy))return fail(18);
        const bool ss=b.ss;
        bool ok=link.set(b,d+68,global,global);
        if(ok)ok=link.set(b,d+128,phy,phy);
        if(ok && ss)ok=link.set(b,d+176,phy,phy);
        b.waitUs(50000);
        // Always release all reset bits that belonged to this transition.
        // If a readback failed, no host start is permitted.
        ok=link.set(b,d+128,phy,0) && ok;
        if(ss)ok=link.set(b,d+176,phy,0) && ok;
        b.waitUs(50000);
        ok=link.set(b,d+68,global,0) && ok;
        return (ok && coreReady() && !(d[68]&global) && !(d[128]&phy) &&
                !(d[176]&phy)) || fail(19);
    }
    bool enter(){
        if(!host || changed || (b.ss && !b.link) || !coreReady() || !halted() || !b.idle() || !b.laneReady())
            return fail(3);
        Page d=b.d,q=b.q;
        saved[0]=d[68];saved[1]=d[71];saved[2]=d[128];saved[3]=d[176];
        saved[4]=q[0x810/4];saved[5]=q[Qmp::ssPresent];
        saved[6]=d[0x12c/4];saved[7]=b.ss ? b.link[0x24/4] : 0;
        saved[8]=q[Qmp::select];
        const unsigned rev=d[0x1a0/4];
        // DWC_usb31 1.70a+ EL_23. Do not assume a revision from the SoC.
        g1Mask=hostMask|((rev>=0x3137302a && rev!=~0u)?ipg:0u);
        for(unsigned v:saved)if(v==~0u)return fail(4);
        changed=true;
        // Only the DWC3 VBUS indication overrides. Actual source and
        // sink negotiation belongs to SOCCP and is never forced by AP.
        // HES .117 is SuperSpeedPlus. Leave the link free to negotiate
        // Gen2x1, Gen1 or HS. Only touch LLUCTL while SS owns PIPE.
        if(!link.set(b,q+0x810/4,1u<<20,0) || !link.set(b,q+Qmp::ssPresent,1u<<24,0) ||
           !link.set(b,q+Qmp::select,2,0) ||
           !resetRole() ||
           !link.set(b,d+128,0x140,0) || !link.set(b,d+176,0x08020000,0) ||
           !link.set(b,d+71,g1Mask,hostMask|((1u<<21)&g1Mask)) ||
           !link.set(b,d+0x12c/4,guctlSprs,guctlSprs) ||
           (b.ss && !link.set(b,b.link+0x24/4,gen1,0)))return fail(5);
        link.trained=false;
        d[68]=(d[68]&~0x3000u)|0x1001;b.sync();
        hostMode=(d[68]&0x3000)==0x1000;
        if(!isHost())return fail(6);
        b.waitUs(20000);
        if(!isHost())return fail(6);
        const uint32_t cap=host[0],length=cap&255;
        if(cap==~0u || length<32 || (length&3) || (cap>>16)<0x100)return fail(7);
        op=host+length/4;
        if(!initialHost())return false;
        // Confirm this is the expected 64-bit HES controller. The IOMapper
        // supplies a separate sub-2 GiB IOVA aperture, never a host PA.
        if(!(host[4]&1) || host[4]==~0u || !(host[1]>>24) || host[1]==~0u ||
           !(host[1]&255))return fail(17);
        resetHost=false;
        return true;
    }
    bool leave(){
        if(!changed)return !hostMode;
        if(!halted() || (hostMode && !resetHost))return fail(13);
        Page d=b.d,q=b.q;
        if(hostMode && !resetRole())return false;
        if(!link.set(b,d+68,0x3001,saved[0]&0x3001))return fail(14);
        hostMode=false;hostAdmitted=false;
        if(!link.set(b,d+71,g1Mask,saved[1]&g1Mask) ||
           !link.set(b,d+0x12c/4,guctlSprs,saved[6]&guctlSprs) ||
           (b.ss && !link.set(b,b.link+0x24/4,gen1,saved[7]&gen1)) ||
           !link.set(b,d+128,0x140,saved[2]&0x140) ||
           !link.set(b,d+176,0x08020000,saved[3]&0x08020000) ||
           !link.set(b,q+Qmp::select,2,saved[8]&2) ||
           !link.set(b,q+0x810/4,1u<<20,saved[4]&(1u<<20)) ||
           !link.set(b,q+Qmp::ssPresent,1u<<24,saved[5]&(1u<<24)))return fail(15);
        b.sync();
        // xHCI has stopped and the connector may already be empty.
        // Validate the restored controls, not the departed receiver.
        if(!wait(b.d+451,1u<<22,1u<<22,200) || !b.releaseReady() || !halted())
            return fail(16);
        changed=false;op=nullptr;resetHost=false;
        return true;
    }
};
}
