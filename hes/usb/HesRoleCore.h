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
    static constexpr unsigned retryDisable=1u<<16,linkFields=0xff00ffu;
    uint32_t saved[11]{};
    unsigned g1Mask=0,g3Mask=0,linkMask=0;
    bool changed=false,hostMode=false,resetHost=false,hostAdmitted=false;
    unsigned failure=0;
    // Read-only register values captured at the first host-mode failure.
    // Reported by the role worker after the controller is left; never
    // used for any decision here.
    uint32_t diagIso=0,diagGctl=0,diagSel=0,diagBranch=0,diagCmd=0,diagSts=0,
             diagGcc10=0,diagGcc11=0,diagGcc27=0,diagRef=0;
    enum HostFault : unsigned {
        HostStartBusy=0x101,HostStartDirty,HostStartError,
        HostResetCommand=0x111,HostResetReady,HostResetHalted,HostResetOwner,
        HostResetError
    };
    // resetStep is latched on exit. A failed ownership check must not
    // itself read a gated window or an xHCI register in peripheral mode.
    unsigned resetStep=0;
    bool lostSnapshot=false;
    bool retiredClean=false;
    void capture(){
        diagIso=unsigned(hostMode)|(b.d?2u:0u)|(b.q?4u:0u)|(b.ss?4096u:0u)|
            (b.phySuspended?8192u:0u)|(b.comboOwned?16384u:0u)|(op?32768u:0u);
        if(!b.d || !b.q || !link.gcc || !b.ref || b.lane.guard())return;
        diagIso|=8u;
        diagGcc10=link.gcc[10];diagGcc11=link.gcc[11];
        diagGcc27=link.gcc[27];diagBranch=link.gcc[28];
        diagRef=b.ref[0x4c/4];
        if(b.refsOn())diagIso|=16u;
        if((diagGcc10&0x80000001u)==1)diagIso|=32u;
        if((diagGcc11&0x80000001u)==1)diagIso|=64u;
        if(b.pipeReady(diagBranch))diagIso|=128u;
        if((diagIso&255u)!=255u)return;
        diagSel=b.q[Qmp::select];
        if((diagSel&0x109u)!=(b.ss?0u:9u))return;
        diagIso|=256u;
        if(b.d[72]!=0x33313130u)return;
        diagIso|=512u;
        if(b.d[80]!=0x4020400au)return;
        diagIso|=1024u;
        diagGctl=b.d[68];
        if((diagGctl&0x3800u)!=0x1000u)return;
        diagIso|=2048u;
        if(!op || !isHost())return;
        diagCmd=op[0];diagSts=op[1];
        if(!(diagCmd&3u) && (diagSts&0x801u)==1)diagIso|=65536u;
    }
    bool fail(unsigned n){
        if(!failure){
            failure=n;
            if(hostMode && !lostSnapshot)capture();
        }
        return false;
    }
    bool failOwner(){return fail(HostResetOwner);}
    bool coreReady() const {
        return b.d && b.q && !b.lane.guard() && b.refsOn() &&
            (link.gcc[10]&0x80000001)==1 && (link.gcc[11]&0x80000001)==1 &&
            b.pipeReady(link.gcc[28]) &&
            (b.q[Qmp::select]&0x109)==(b.ss?0u:9u) &&
            b.d[72]==0x33313130 && b.d[80]==0x4020400a;
    }
    bool isHost() const {return hostMode && coreReady() && (b.d[68]&0x3800)==0x1000;}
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
        diagIso=diagGctl=diagSel=diagBranch=diagCmd=diagSts=0;
        diagGcc10=diagGcc11=diagGcc27=diagRef=0;
        resetStep=blankReads=0;
        lostSnapshot=false;
        retiredClean=false;
        hostAdmitted=true;
        return true;
    }
    // A reset can already be in progress after synchronous termination.
    // Wait for that command without modifying USBCMD during HCRST/CNR.
    // The millisecond delays here sleep in the USB role worker.
    // aj79f8: after HCRST, all clocks and UTMI/PIPE checks passed but
    // GSNPSID was unreadable (step 3, check 9). Test the wrapper before
    // every probe. Never touch xHCI or a later core register until the
    // identity, hardware parameters and direction have all returned.
    enum ResetView { Accessible, PipeGap, BlankId, Lost };
    ResetView resetView() const {
        if(!hostMode || !hostAdmitted || !op || !b.d || !b.q || !link.gcc ||
           !b.ref || b.lane.guard() || !b.refsOn() ||
           (link.gcc[10]&0x80000001u)!=1 || (link.gcc[11]&0x80000001u)!=1)
            return Lost;
        const unsigned branch=link.gcc[28];
        if(!b.pipeReady(branch)){
            if(branch!=~0u && (branch&1u)==unsigned(!b.phySuspended))return PipeGap;
            return Lost;
        }
        if((b.q[Qmp::select]&0x109u)!=(b.ss?0u:9u))return Lost;
        const unsigned id=b.d[72];
        // Only the two bus idle values, and only while waiting for an
        // already issued HCRST. A different responding IP is never ours.
        if((!id || id==~0u) && resetStep==3)return BlankId;
        if(id!=0x33313130u || b.d[80]!=0x4020400au ||
           (b.d[68]&0x3800u)!=0x1000u)return Lost;
        return Accessible;
    }
    unsigned blankReads=0;
    bool waitReset(Page reg,unsigned mask,unsigned want,unsigned ms,unsigned why){
        unsigned gaps=0;
        for(unsigned i=0;i<=ms;i++){
            b.sync();
            const auto view=resetView();
            if(view!=Accessible && !lostSnapshot){
                capture();
                lostSnapshot=true;
            }
            if(view==Lost)return failOwner();
            if(view==BlankId){
                // Keep the CB3 mapping and the original reset deadline.
                // No command reissue, no power cycle and no busy-wait.
                ++blankReads;
                if(i==ms)return failOwner();
            }else if(view==PipeGap){
                if(++gaps>20 || i==ms)return failOwner();
            }else{
                if(blankReads || gaps){
                    b.sync();
                    if(!isHost())return failOwner();
                }
                uint32_t v=*reg;
                if(v==~0u)return fail(why);
                if((v&mask)==want){
                    lostSnapshot=false;
                    return true;
                }
            }
            if(i!=ms)b.waitUs(1000);
        }
        return fail(why);
    }
    bool finishHostReset(){
        b.waitUs(1000);
        resetStep=3;
        if(!waitReset(op,2,0,500,HostResetCommand))return false;
        resetStep=4;
        if(!waitReset(op+1,0x800u,0,500,HostResetReady))return false;
        resetStep=5;
        if(!waitReset(op+1,1,1,100,HostResetHalted))return false;
        if(!isHost())return failOwner();
        if(!halted())return fail(HostResetHalted);
        if(op[1]&0x1004u)return fail(HostResetError);
        resetHost=true;
        return true;
    }
    // AppleUSBXHCI may already have reset the controller in stop(). Only
    // accept reset-equivalent state after the service, interrupts and every
    // DMA lease have drained. Otherwise retain the normal HCRST protocol.
    // Require two full snapshots including the event ring registers; a
    // halted flag alone is not proof. DWC3 role reset in leave() stays.
    bool resetState() const {
        if(!host || !op || !hostAdmitted || !isHost())return false;
        constexpr unsigned size=0x8000;
        const unsigned runtime=host[6],intrs=(host[1]>>8)&2047u;
        if(!intrs || intrs>32 || (runtime&31u) || runtime<0x400u ||
           runtime>size-32u*(1u+intrs))return false;
        for(unsigned pass=0;pass<2;pass++){
            b.sync();
            if(!isHost() || op[0] || (op[1]&0x1f05u)!=1u ||
               (op[6]&~1u) || op[7] || op[12] || op[13] || op[14])return false;
            for(unsigned i=0;i<intrs;i++){
                const auto p=host+runtime/4+8*(i+1);
                if((p[0]&3u) || p[2] || p[4] || p[5] || p[6] || p[7])return false;
            }
        }
        return isHost() && !op[0] && (op[1]&0x1f05u)==1u;
    }
    bool halt(bool drained=false){
        if(!hostMode)return halted();
        if(!hostAdmitted || !op || !isHost())return fail(9);
        if(resetHost && halted())return true;
        resetStep=1;
        uint32_t cmd=op[0];
        if(cmd==~0u)return fail(10);
        if(cmd&2)return finishHostReset();
        if(op[1]&0x800u){
            if(!waitReset(op+1,0x800u,0,500,HostResetReady))return false;
            if(!isHost())return failOwner();
            cmd=op[0];
            if(cmd==~0u)return fail(10);
            if(cmd&2)return finishHostReset();
        }
        if(!cmd && drained && resetState()){
            resetStep=6;
            resetHost=retiredClean=true;
            return true;
        }
        resetStep=2;
        if(!isHost())return failOwner();
        // A power callback may have started a reset while the last
        // interrupter snapshot was being read. Never write the old command
        // over it, nor take over a schedule that has just started running.
        const unsigned now=op[0];
        if(now==~0u)return fail(10);
        if(now&2)return finishHostReset();
        if((now&1) && !(cmd&1))return fail(HostStartBusy);
        if((op[1]&0x800u) || now!=cmd)return fail(HostResetReady);
        if(cmd&1){op[0]=cmd&~1u;b.sync();}
        if(!wait(op+1,1,1,100) || !halted())return fail(11);
        if(!isHost() || (op[0]&3) || (op[1]&0x801u)!=1u)return failOwner();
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
        // .117 dwc3_otg_start_host 89ec..8a5c applies the GUCTL1 and
        // GUCTL3 settings together. Only 1.70a uses the two D010 fields
        // (8b84..8bf0). Never touch that SS window on a four-lane DP link.
        const bool el23=rev>=0x3137302a && rev!=~0u;
        g1Mask=hostMask|(el23?ipg:0u);
        g3Mask=el23?retryDisable:0u;
        linkMask=b.ss && rev==0x3137302a?linkFields:0u;
        saved[9]=g3Mask?d[0x60c/4]:0;
        saved[10]=linkMask?b.link[4]:0;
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
           (g3Mask && !link.set(b,d+0x60c/4,g3Mask,g3Mask)) ||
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
        if(linkMask && (!link.set(b,b.link+4,0xff0000u,0x60000u) ||
                        !link.set(b,b.link+4,0xffu,5u)))return fail(5);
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
           (g3Mask && !link.set(b,d+0x60c/4,g3Mask,saved[9]&g3Mask)) ||
           (linkMask && !link.set(b,b.link+4,linkMask,saved[10]&linkMask)) ||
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
