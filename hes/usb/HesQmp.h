// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include "stock243.h"
extern "C" const unsigned short hes_usb_qmp_table[166][2];
namespace hesusb {
// HES-W00 USB side of the combo PHY. The DP transmitter and the
// disabled SE5 redriver are never configured here. Both domains,
// ref clocks, M31 and the eUSB2 repeater must already be on (Stock243).
struct Qmp {
    using Page=volatile uint32_t *;
    enum Failure : unsigned { OK, Mapping, Handoff, Pin, Mux, Reset, Power,
        Readback, Timeout, Orientation, Clock, Restore, Session, Ownership };
    Page phy,domain,gcc,orientation;
    unsigned error=0,detail=0;
    bool reverse=false;
    bool trained=false;
    // .117 gcc-canoe.ko: 0 is the live PIPE clock, 2 is bi_tcxo.
    // The inherited live parent is not an idle parent after PCS shutdown.
    static constexpr unsigned idleParent=2;
    static constexpr unsigned select=0x808/4,ssPresent=0x830/4;
    static constexpr unsigned pwr=0x1e40/4,sw=0x1e00/4,pcs=0x1e14/4,start=0x1e44/4;
    bool fail(Failure why,unsigned off=0){
        if(!error){error=why;detail=off;}
        return false;
    }
    unsigned speedFailure() const {
        // The USB log itself is unreachable if this step fails. Preserve
        // the failing check in HESUSBResult for the on-device window.
        if(error==Handoff){
            if(detail&0x1000u)return 0xe60e2000u|(detail&4095);
            return 0xe60e3000u|(detail&4095);
        }
        return 0xe60e0100u|error;
    }
    bool safe(Stock243 &b) const {
        return phy && domain && gcc && orientation && b.q && b.ref && b.eud &&
            b.d && b.sync && b.waitUs && b.lane.q==b.q &&
            b.lane.common==phy && b.lane.pcs==phy+1024 &&
            b.lane.gcc==gcc && b.lane.aux==domain && !b.lane.guard() &&
            b.refsOn() && (gcc[10]&0x80000001u)==1 && (gcc[11]&0x80000001u)==1 &&
            (b.phySuspended?b.pipeReady(gcc[28]):(gcc[28]&1u)!=0) && !(b.eud[0]&1);
    }
    bool sample(Stock243 &b,bool &flipped) const {
        if(!orientation)return false;
        const unsigned cfg=orientation[0],pin=orientation[1];
        // GPIO60 is input-only and is already selected by firmware.
        if((cfg&0x23c) || pin==~0u)return false;
        b.waitUs(60);b.sync();
        if(cfg!=orientation[0] || pin!=orientation[1])return false;
        flipped=(pin&1)!=0;
        return true;
    }
    bool set(Stock243 &b,Page reg,unsigned mask,unsigned value) const {
        const unsigned v=*reg;
        if(v==~0u || (value&~mask))return false;
        if((v&mask)!=value){
            *reg=(v&~mask)|value;
            b.sync();
        }
        return (*reg&mask)==value && *reg!=~0u;
    }
    bool clock(Stock243 &b,bool utmi){
        // No DWC3 access while CLK_DIS is set. Always release the gate
        // even if selecting the requested source fails.
        Page q=b.q+select;
        if(!safe(b) || (*q&0x100) || (!utmi && (gcc[28]>>31)))return fail(Mux);
        if((*q&9)==(utmi?9u:0u))return true;
        const unsigned old=*q;
        if(!set(b,q,256,256)){
            set(b,q,256,0);
            return fail(Mux);
        }
        b.waitUs(100);
        bool ok=set(b,q,9,utmi?9:0);
        if(!ok)set(b,q,9,old&9);
        b.waitUs(100);
        ok=set(b,q,256,0) && ok;
        b.waitUs(100);
        return (ok && (*q&0x109)==(utmi?9u:0u)) || fail(Mux);
    }
    bool pipe(Stock243 &b,bool up){
        // .117 msm_ssphy_qmp_init: 1000 short PCS polls at startup.
        // Retain the longer clock-off window for rollback.
        for(unsigned i=0;i<(up?1000u:500u);++i){
            b.sync();
            if(!safe(b))return fail(Power);
            const unsigned v=phy[pcs],branch=gcc[28];
            if(v==~0u || branch==~0u)return fail(Power);
            if((!(v&64))==up && (!(branch>>31))==up)return true;
            b.waitUs(up?2u:20u);
        }
        return fail(Timeout,phy[pcs]&255);
    }
    // phy-msm-ssusb-qmp.ko .117, msm_ssphy_qmp_set_suspend
    // 0x12f0..0x134c (combo, no cable, no external DP owner).
    // Change MODE while the common bank is powered. Flush that write
    // before powering down PCS. Do not read PCS after the final strobe.
    template<class Write> bool parkCombo(Stock243 &b,Write write){
        write(0,1);b.sync();
        if(!safe(b) || (phy[0]&3)!=1)return fail(Restore,1);
        write(0x1e40,0);b.sync();
        return safe(b) || fail(Power,2);
    }
    // .117 gcc-canoe.ko gcc_usb3_prim_phy_pipe_clk and clk-qcom.ko
    // clk_branch_toggle. This is the PIPE gate only. Change the parent
    // with the gate disabled. Check the enable vote twice on UTMI,
    // without sampling powered-down PCS or polling CLK_OFF.
    bool pipeVote(Stock243 &b,bool on){
        if(!set(b,gcc+28,1,unsigned(on)))return fail(Clock,on?10:5);
        if(!(gcc[28]&2))b.waitUs(10);
        for(unsigned i=0;i<2;i++){
            b.sync();
            if(b.lane.guard() || !b.refsOn() || (domain[0]&1) || (domain[2]&1) ||
               (b.q[select]&0x109)!=9)return fail(Power,on?11:6);
            const unsigned v=gcc[28];
            if(v==~0u)return fail(Power,on?11:6);
            if(bool(v&1)!=on)return on?fail(Clock,10):fail(Timeout,7);
        }
        return true;
    }
    bool suspend(Stock243 &b){
        if(!b.ss || !b.comboOwned || !b.parked || b.phySuspended ||
           !safe(b))return fail(Ownership,3);
        if(!b.releaseReady())return fail(Ownership,12);
        if((domain[0]&1) || (domain[2]&1))return fail(Reset,13);
        if(!b.postResetIdle(47))return fail(Handoff,14);
        // The controller has stopped and the CB3 lease is gone. The
        // bootloader also drops DCFG to HS before selecting UTMI.
        if(!set(b,b.d+448,7,0))return fail(Session,4);
        if(!clock(b,true))return false;
        if(!parkCombo(b,[&](unsigned off,unsigned val){phy[off/4]=val;}))return false;
        // .117 msm_ssphy_qmp_enable_clks(false): PIPE off before
        // switching its parent. Keep AUX and the common clocks for DP.
        if(!pipeVote(b,false))return false;
        if(!set(b,gcc+29,3,idleParent))return fail(Clock,8);
        b.ss=false;b.comboOwned=false;b.phySuspended=true;trained=false;
        return (b.laneReady() && b.idle()) || fail(Restore,9);
    }
    bool stop(Stock243 &b){
        if(!safe(b) || (b.comboOwned ? (phy[0]&3)!=3 : (phy[0]&2)!=0))
            return fail(Ownership);
        if(!clock(b,true))return false;
        if(!set(b,b.q+ssPresent,1u<<24,0) || !set(b,phy+start,3,0) ||
           !set(b,phy+sw,1,1) || !set(b,phy+pwr,1,0) ||
           !set(b,phy+7,15,0) || !set(b,phy+1,1,1))
            return fail(Restore);
        // The DP worker has relinquished the lanes. Restore USB-only
        // while the common bank is accessible and the PCS is in reset.
        if(b.comboOwned && !set(b,phy,3,1))return fail(Restore);
        if(!set(b,phy+2,1,0))return fail(Restore);
        b.comboOwned=false;
        b.ss=false;trained=false;
        return pipe(b,false) && b.laneReady();
    }
    // .117 phy-msm-ssusb-qmp::msm_ssphy_qmp_init (combo, no DP owner).
    // These are writes, including the second pair of power strobes. A
    // read/modify/write helper would skip those strobes on equal values.
    template<class Write> bool program(Stock243 &b,bool rev,Write write){
        write(8,1);write(0x1e40,1);b.sync();
        if(!safe(b))return fail(Power);
        write(4,1);write(4,0);
        write(0x1c,15);write(0x10,rev?3u:2u);write(0,3);
        b.sync();
        const unsigned mode=phy[0];
        if(mode==~0u || (mode&3u)!=3u)return fail(Power);
        b.comboOwned=true;
        write(0x1c,0);b.sync();
        if(!safe(b) || (phy[4]&3u)!=(rev?3u:2u) || (phy[7]&15u))return fail(Power);
        write(8,1);write(0x1e40,1);b.sync();
        if(!safe(b))return fail(Power);
        // A lane assigned to DP need not mirror USB TX/RX writes. In
        // particular i96QAL stopped at TXB + 0x3c before starting PCS.
        if(!hes_usb_qmp_table[0][0] && !hes_usb_qmp_table[0][1])return fail(Power,0x7f1);
        for(const auto &v:hes_usb_qmp_table)write(v[0],v[1]);
        b.sync();
        if(!safe(b))return fail(Power);
        write(0x1e00,0);write(0x1e44,3);b.sync();
        if(!safe(b))return fail(Power);
        if((phy[sw]&1) || (phy[start]&3)!=3)return fail(Readback,0x1e44);
        return true;
    }
    bool train(Stock243 &b,bool rev){
        if(!safe(b) || b.comboOwned || (phy[0]&2) || (b.q[select]&0x109)!=9 ||
           (domain[0]&1) || (domain[2]&1))return fail(Ownership);
        // GCC Canoe resets 27 (global, +50008), 29 (PHY, +50000).
        // .117 msm_ssphy_qmp_init asserts global first, releases it last.
        if(!set(b,gcc+29,3,0))return fail(Clock);
        if(b.phySuspended){
            if(!pipeVote(b,true))return false;
            b.phySuspended=false;
            if(!safe(b))return fail(Power,11);
        }
        bool ok=set(b,domain+2,1,1);
        if(ok)ok=set(b,domain,1,1);
        b.waitUs(20);
        ok=set(b,domain,1,0) && ok;
        ok=set(b,domain+2,1,0) && ok;
        b.waitUs(20);
        if(!ok || !safe(b))return fail(Reset);
        if(!program(b,rev,[&](unsigned off,unsigned value){phy[off/4]=value;}))return false;
        if(!pipe(b,true))return false;
        bool pin=false;
        if(!sample(b,pin) || pin!=rev)return fail(Orientation);
        if(!set(b,b.q+ssPresent,1u<<24,b.parked?0u:1u<<24) || !clock(b,false))return fail(Clock);
        b.ss=true;reverse=pin;
        if(!set(b,b.d+176,(1u<<18)|(1u<<27),1u<<27) || !b.laneReady())
            return fail(Session);
        trained=b.parked;
        return true;
    }
    // The HS and SS suspend policies can still be latched from firmware
    // or an abort. Observe the same halted, endpoint-free controller before
    // touching either bit. Never issue a reset or touch an inherited TRB
    // to make a busy endpoint look idle.
    bool parkedHandoff(Stock243 &b){
        unsigned flags=0;
        for(unsigned pass=0;;++pass){
            if(!b.wrapperReady() || (b.q[select]&0x109u)!=(b.ss?0u:9u))return fail(Handoff,4);
            if(!b.powered())return fail(Handoff,4);
            if(!b.refsOn())return fail(Handoff,2);
            if((b.q[0x810/4]&0x10100000u)!=0x10000000u)return fail(Handoff,5);
            bool settling=false;
            if(b.idle(true,&flags,&settling,true))break;
            // A read-only grace period for the last EP2/3 CMDACT or
            // controller halt indication. All checks run again on wake.
            if(pass==20 || (!settling && flags!=0x810 && flags!=0x820 && flags!=0x830))
                return fail(Handoff,0x1000|flags);
            b.waitUs(1000);
        }
        if(!set(b,b.d+128,0x140u,0) || !set(b,b.d+176,1u<<17,0))
            return fail(Handoff,6);
        if(!b.idle(false,&flags))return fail(Handoff,0x1000|flags);
        return true;
    }
    // Only while the UDC is halted and the previous DMA context is gone.
    // true means a usable USB2 or USB3 path. b.ss says which one. Never
    // proceed on a partial rollback, especially if PIPE did not stop.
    bool selectSpeed(Stock243 &b,bool wantSS){
        error=detail=0;
        // A new UCSI generation can arrive before Detached was sampled.
        // Always relinquish an owned, parked SS lane before qualifying
        // the new cable, even on the same pair. A receiver that has lost
        // lock belongs to the *old* connection. suspend() checks the
        // stopped controller, clocks and ownership before any write.
        if(b.parked && b.ss && b.comboOwned){
            if(!suspend(b))return false;
            if(!wantSS)return true;
        }
        if(b.parked){
            if(!parkedHandoff(b))return false;
        }else if(!b.idle())return fail(Handoff,1);
        if(!b.refsOn())return fail(Handoff,2);
        if(!b.releaseReady())return fail(Handoff,3);
        if(!safe(b)){fail(Mapping);return !b.ss;}
        bool pin=false;
        if(wantSS && !sample(b,pin)){fail(Pin);wantSS=false;}
        if(b.ss && wantSS && (phy[4]&3)==(pin?3u:2u) && b.laneReady()){
            reverse=pin;
            return true;
        }
        if(b.ss && !stop(b))return false;
        if(!wantSS)return true;
        if(!hes_usb_qmp_table[0][0] && !hes_usb_qmp_table[0][1]){
            fail(Power,0x7f1);
            return b.idle();
        }
        if((phy[0]&2) || (domain[0]&1) || (domain[2]&1))return fail(Ownership);
        const unsigned saved=gcc[29]&3;
        if(saved!=0 && saved!=idleParent)return fail(Clock,12);
        if(train(b,pin))return true;
        // Never execute cold rollback against a still-gated bank.
        if(b.phySuspended)return false;
        if(!safe(b) || (domain[0]&1) || (domain[2]&1) ||
           !stop(b) || !set(b,gcc+29,3,saved)){
            error=Restore;
            return false;
        }
        return b.idle();
    }
};
}
