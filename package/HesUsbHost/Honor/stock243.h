#pragma once
#include "../HesHonorMmio.h"
#include "preflight172.h"
#include "photo243.h"
#include "ss243.h"

namespace hesusb {
// HES-W00 warm device handoff. Offsets in the programming lists are relative
// to USB30_PRIM (not the 4 KiB XDCI window). See D243-stock-usb.md.
struct Stock243 {
    using Page=heshonor::Page<true>;
    using Input=heshonor::Page<false>;
    static constexpr unsigned linkPage=0xa60d000,refPage=0x1fd5000;
    static constexpr unsigned hsPage=0x88e3000,eudPage=0x88e2000;
    static constexpr unsigned readyPhy=0x496b,readyRepeater=11;
    static constexpr unsigned gctl=0xc110,pipe=0xc2c0,phy=0xc200,mux=0xf8808;
    static constexpr unsigned valid=0x800,super=0x400,complete=0x3ff;
    struct Change {unsigned offset,mask,bits;};
    // UsbConfigDxe 6a98..6af4. Keep the two separate ORs and both stalls.
    static constexpr Change highSpeed[]={
        {mux,256,256},{mux,1,1},{mux,8,8},{mux,512,0},{mux,256,0}
    };
    static constexpr Change superSpeed[]={{pipe,1u<<18,0},{pipe,1u<<27,1u<<27}};
    // 6af8..6b9c, then 664c..6658 on the production device path.
    static constexpr Change common[]={
        {0xf8828,2,2},{gctl,1,1},{pipe,0x400,0x400},{pipe,1u<<27,1u<<27},
        {0xd010,255,5},{0xd010,0xff0000,0x60000},
        {0xc11c,1u<<24,1u<<24},{0xc11c,1u<<31,1u<<31},{0xc11c,0xe00000,0x600000},
        {phy,256,0},{phy,256,256}
    };
    // UsbfnDwc3Dxe 38cc..39bc, 3ba4..3c10. Run only in the controller's
    // first successful reset callback, before native event or endpoint setup.
    static constexpr Change afterReset[]={
        {0xc704,0xf00000,0xf00000},{0xc704,0x1f000000,0x10000000},
        {0xc100,14,14},{0xc104,0xf00,0xe00},
        {phy,256,0},{phy,64,0},{pipe,1,0},
        {gctl,1u<<16,0},{gctl,0x3000,0x2000},{gctl,0xfff80000,0x100000},
        {0xc700,0x400000,0x400000}
    };

    Page d,q,link,ref;
    Input m31,eud;
    Ss243 lane;
    bool ss;
    void (*sync)();
    void (*waitUs)(unsigned);
    unsigned fault=0;
    // The controller's view of the cable is independent of QMP readiness.
    // A parked peripheral owns no VBUS indication while the role changes.
    bool parked=false;
    // Only our .117 PHY sequence can claim the USB3+DP common layout.
    // A firmware handoff with DP already enabled is not ours to reset.
    bool comboOwned=false;
    // The .117 disconnect state differs from a cold UEFI handoff. Only
    // the PIPE branch has been gated. The common bank is still available
    // to the DP worker. No PCS status/start read is valid in this state.
    bool phySuspended=false;
    bool pipeReady(unsigned branch) const {
        if(branch==~0u || (phySuspended && (ss || comboOwned)))return false;
        // On .117 the PIPE gate is BRANCH_HALT_DELAY. Once parked on
        // UTMI, its CLK_OFF indication need not follow the enable vote.
        // Keep the strict bootloader and active-link checks unchanged.
        if(phySuspended)return !(branch&1);
        return (branch&0x80000001u)==(ss?1u:0x80000001u);
    }
    enum Reason : unsigned {mapping=1,ownership,phyState,repeaterState,unexpected,
                            unstable,readback,lostIdle,finalState};
    bool reject(unsigned step,Reason reason,unsigned detail=0){
        if(!fault)fault=0xc0000000u|(step<<16)|(unsigned(reason)<<12)|(detail&4095);
        return false;
    }
    bool wrapperReady() const {
        if(!d || !q || !ref || !link || !m31 || !eud || lane.q!=q ||
           !lane.common || lane.guard())return false;
        for(unsigned i=10;i<=11;++i)if((lane.gcc[i]&0x80000001)!=1)return false;
        unsigned branch=lane.gcc[28],present=q[0x830/4];
        return pipeReady(branch) &&
            present!=~0u && bool(present&(1u<<24))==(ss && !parked) && !(eud[0]&1);
    }
    bool powered() const {
        return wrapperReady() && d[72]==0x33313130 && d[80]==0x4020400a;
    }
    bool laneReady() const {
        // The existing 0xc16 handoff has both SS resets asserted. An already
        // running SS link must have a live PIPE, no DP owner and both starts.
        if(!powered())return false;
        if(phySuspended){
            // Only the common bank and the always-on wrapper may be used
            // after PCS power-down. The DP owner restores MODE before
            // returning to this code. Reject a live/foreign DP owner.
            for(unsigned i=0;i<2;i++){
                sync();
                if(!powered() || (q[0x808/4]&0x109)!=9 ||
                   (lane.common[0]&3)!=1 || (lane.common[1]&1) ||
                   !(lane.common[2]&1) || (lane.common[7]&15))return false;
            }
            return true;
        }
        unsigned combo=lane.combo(d,sync),pcs=lane.sample(d,sync);
        return (!comboOwned || ss) && combo==(ss?(comboOwned?0x82eu:0x826u):0xc16u) &&
            (pcs&~0x400u)==(ss?(parked?0x82eu:0x8aeu):0x871u);
    }
#ifdef HES_USB_DUAL_ROLE
    // Retiring an owned USB lane is different from offering a live lane
    // to a host. .117 msm_ssphy_qmp_set_suspend does not wait for the
    // receiver to be ready with the cable out. Check the actual ownership,
    // power and reset controls twice. Do not inspect PHYSTATUS here.
    bool releaseReady() const {
        if(!parked || !ss || phySuspended)return laneReady();
        for(unsigned pass=0;pass<2;pass++){
            sync();
            if(!powered() || !refsOn() || !lane.pcs || !lane.common ||
               (q[0x808/4]&0x109) || (q[0x810/4]&0x10100000)!=0x10000000 ||
               (d[0x14c/4]&3)!=2 || (d[176]&0x80020000u))return false;
            const unsigned mode=lane.common[0],reset=lane.common[1],on=lane.common[2];
            // USB-only firmware hands off MODE=1. We can retire this
            // receiver, never a MODE=3 combination that we did not train.
            if(mode==~0u || (mode&3)!=(comboOwned?3u:1u) || (reset&1) || on==~0u ||
               !(on&1) || (lane.common[7]&15))return false;
            const unsigned sw=lane.pcs[0xe00/4],pwr=lane.pcs[0xe40/4],start=lane.pcs[0xe44/4];
            if((sw&1) || pwr==~0u || !(pwr&1) || start==~0u || (start&3)!=3)return false;
        }
        return true;
    }
    // QSCRATCH is a local indication to DWC3. SOCCP still owns the
    // physical source/sink switch, power negotiation and VBUS.
    bool deviceSession(bool enable){
        constexpr unsigned hs=0x810/4,ssCtl=0x830/4,hsValid=1u<<20,ssValid=1u<<24;
        constexpr unsigned swSelect=1u<<28;
        if(!powered() || !refsOn() || (d[68]&0x3800)!=0x2000 ||
           (d[449]&(enable?0xc0000000u:0x40000000u)))return false;
        const unsigned h=q[hs],s=q[ssCtl];
        if(h==~0u || s==~0u || !(h&swSelect) || bool(h&hsValid)==parked)return false;
        if(parked!=enable)return true;
        // .117 dwc3_otg_start_peripheral, +0xcc / +0x314. Preserve the
        // firmware's SW_SESSVLD_SEL. Changing bit 28 with VBUS_VALID
        // disconnects the software override before DWC3 sees the edge.
        // Both directions publish the HS indication first, then SS.
        const unsigned hsTarget=enable?hsValid:0,ssTarget=enable && ss?ssValid:0;
        q[hs]=(h&~hsValid)|hsTarget;sync();
        if(q[hs]==~0u || (q[hs]&(hsValid|swSelect))!=(swSelect|hsTarget))return false;
        if((s&ssValid)!=ssTarget){
            q[ssCtl]=(s&~ssValid)|ssTarget;sync();
            if((q[ssCtl]&ssValid)!=ssTarget || q[ssCtl]==~0u)return false;
        }
        if(!enable){
            // The glue also releases PIPE SUSPHY on disconnect before
            // waiting for the gadget disconnect event (0xc2c0 bit 17).
            const unsigned v=d[176];
            if(v&0x80000000u)return false;
            if(v&(1u<<17)){
                d[176]=v&~(1u<<17);sync();
                if(d[176]&(0x80000000u|(1u<<17)))return false;
            }
        }
        parked=!enable;
        return powered() && (q[hs]&(hsValid|swSelect))==(swSelect|hsTarget);
    }
#endif
    bool idle(bool allowHsSuspend=false,unsigned *detail=nullptr,bool *settling=nullptr,
              bool allowPipeSuspend=false,bool cold=false) const {
        if(detail)*detail=0x800; // wrapper/clocks or PHY unavailable
        if(settling)*settling=false;
        sync();
        if(!powered())return false;
        Preflight172 p{};
        unsigned changed=0;
        bool unsafeHandoff=false;
        auto read=[&](unsigned off){
            const uint32_t value=d[off/4];
            // Check the very same two DSTS samples as the ownership
            // predicate. A third read can miss a transient loss of HALT.
            if(cold && off==0x70c && (value&0xff400000u)!=0x00400000u)
                unsafeHandoff=true;
#ifdef HES_USB_DUAL_ROLE
            // CEytWe E60B3200. DSTS[21:0] is link state, RX FIFO,
            // SOFFN and connection speed, all allowed to move after
            // disconnect. Retain DEVCTRLHLT in BOTH samples. Never mask
            // a dead bus or weaken the cold handoff or DMA checks.
            if(parked && off==0x70c && value!=~0u)return Preflight172::clockStatus(value);
#endif
            return value;
        };
#ifdef HES_USB_DUAL_ROLE
        auto bulkIdle=[&](){
            if(!parked && !cold)return true;
            const unsigned out=d[523],in=d[527];
            if(out==~0u || in==~0u){if(detail)*detail=1;return false;}
            if(!((out|in)&0x400u))return true;
            if(detail)*detail=0x800u|((out&0x400u)?16u:0u)|((in&0x400u)?32u:0u);
            return false;
        };
        if(!bulkIdle())return false;
#endif
        p.sample(read,true);
        sync();
        if(!powered())return false;
        p.sample(read,false,&changed);
#ifdef HES_USB_DUAL_ROLE
        if(!bulkIdle())return false;
#endif
        if(d[128]&(allowHsSuspend?0x80000000u:0x80000040u)){
            if(detail)*detail=0x840;
            return false;
        }
        if(d[176]&(allowPipeSuspend?0x80000000u:0x80020000u)){
            if(detail)*detail=0x880;
            return false;
        }
        if(unsafeHandoff){
            if(detail)*detail=(p.flags&1)?1:((p.flags&4)?4:0x808);
            return false;
        }
        if(detail)*detail=p.flags;
        // DSTS can change as the PHY samples the new DCFG speed. Permit
        // another read only when both DCTL samples were stopped, with
        // neither a reset nor a pending command, address, ring or endpoint.
        if(settling && p.flags && !(p.flags&~6u) && !(changed&~(1u<<3)) &&
           !(p.first[1]&0xc0000000u) && !(d[449]&0xc0000000u))
            *settling=true;
        return !p.flags;
    }
    bool postResetIdle(unsigned step){
        // GwMhwh C02D8000: the last check rejected a single sample pair.
        // Never repeat a write. Require a fresh, completely stable pair,
        // even after a transient DSTS change. No delay on a steady port.
        unsigned detail=0;
        for(unsigned pass=0;pass<=8;pass++){
            bool settling=false;
            if(idle(step>=33 && step<=38,&detail,&settling))return true;
            if(!settling || pass==8 || !waitUs)break;
            waitUs(pass<4?25u:1000u);
        }
        return reject(step,lostIdle,detail);
    }
    Page reg(unsigned offset) const {
        if(offset==0xf8808 || offset==0xf8810 || offset==0xf8828)
            return q+(offset-0xf8000)/4;
        if(offset==0xd010)return link+4;
        switch(offset){
            case 0xc100:case 0xc104:case gctl:case 0xc11c:case phy:case pipe:
            case 0xc700:case 0xc704:return d+(offset-0xc000)/4;
            default:return nullptr;
        }
    }
    bool update(unsigned step,Page p,unsigned mask,unsigned bits,unsigned expected=~0u){
        // Only the post-reset steps through the SUSPHY clear may see bit 6.
        if(step>=33){
            if(!postResetIdle(step))return false;
        }else if(!idle())return reject(step,lostIdle);
        return writeChecked(step,p,mask,bits,expected);
    }
private:
    bool writeChecked(unsigned step,Page p,unsigned mask,unsigned bits,unsigned expected=~0u){
        if(fault || !p || (bits&~mask))return reject(step,mapping);
        unsigned old=*p;
        if(old==~0u)return reject(step,unexpected);
        if(expected!=~0u && old!=expected)return reject(step,unstable);
        unsigned next=(old&~mask)|bits;
        sync();
        if(!powered() || (d[449]&0xc0000000) || *p!=old)return reject(step,unstable);
        *p=next;
        sync();
        if(!powered() || *p!=next)return reject(step,readback);
        return true;
    }
    bool switchUtmi(unsigned expected){
        if(ss || !refsOn() || (expected&0x109))return reject(11,lostIdle);
        // While CLK_DIS is set, only read the always-on wrapper and clock
        // controls. A DWC3 read here could wait for the clock we just gated.
        auto p=q+0x808/4;
        unsigned step=11;
        for(auto c:highSpeed){
            sync();
            if(!wrapperReady() || !refsOn() || *p!=expected)return reject(step,unstable);
            expected=(expected&~c.mask)|c.bits;
            *p=expected;
            sync();
            if(!wrapperReady() || *p!=expected)return reject(step,readback);
            if(step==11 || step==14)waitUs(100);
            ++step;
        }
        return true;
    }
public:
    template<unsigned N> bool apply(unsigned step,const Change (&seq)[N]){
        for(unsigned i=0;i<N;++i){
            auto c=seq[i];
            if(!update(step+i,reg(c.offset),c.mask,c.bits))return false;
        }
        return true;
    }
    bool refsOn() const {
        unsigned hs=ref[0x5c/4];
        if(hs==~0u || !(hs&1))return false;
        unsigned usb3=ref[0x4c/4];
        return usb3!=~0u && (usb3&1);
    }
    // One 12-bit sample. Bit 5 flips its expectation after the successful
    // reset because Usbfn clears ENBLSLPM. No writes on a failed reset.
    unsigned sample(bool post,bool deferred=false) const {
        unsigned last=0;
        for(unsigned pass=0;pass<2;++pass){
            sync();
            if(!powered())return 1;
            unsigned a=q[0x808/4],b=q[0x828/4],c=d[68],p=d[176],l=link[4],
                     u=d[0x11c/4],h=d[128],s=q[0x810/4],speed=d[448];
            if(a==~0u || b==~0u || c==~0u || p==~0u || l==~0u || u==~0u ||
               h==~0u || s==~0u || speed==~0u)return 2;
            unsigned v=valid|(ss?super:0u)|
                unsigned((a&(ss?0x109u:0x309u))==(ss?0u:9u))|
                (b&2)|((c&1)<<2)|
                (unsigned((p&0x8000400)==0x8000400 && (!ss || !(p&0x40000)))<<3)|
                (unsigned((l&0xff00ff)==0x60005)<<4)|
                (unsigned((h&0x80000140)==(post?0u:256u))<<5)|
                (unsigned((u&0x81e00000)==0x81600000)<<6)|
                (unsigned((s&0x10100000)==(deferred?0x10000000u:0x10100000u))<<7)|
                (unsigned((speed&7)==(ss?5u:0u))<<8)|(unsigned(refsOn())<<9);
            if(pass && last!=v)return 3;
            last=v;
        }
        return last;
    }
    bool start(unsigned rep,bool deferred=false){
        unsigned detail=0;
        auto stopped=[&](){
#ifdef HES_USB_DUAL_ROLE
            if(deferred){
                // tjMR35 C0108000: DSTS can change just as the boot mux
                // ungates. Re-sample the entire idle predicate before
                // writing anything else. No retry of a write, lost HALT,
                // new endpoint, address, interrupt or DMA ownership.
                for(unsigned pass=0;;++pass){
                    bool settling=false;
                    if(idle(false,&detail,&settling,false,true))return true;
                    if(!settling || detail!=2 || pass>=8 || !waitUs)return false;
                    waitUs(pass<4?25u:1000u);
                }
            }
#endif
            return idle(false,&detail);
        };
        return startStopped(rep,deferred,stopped,detail);
    }
    // UEFI UsbConfigDxe InitCommon always precedes Usbfn's CSFTRST.
    // A stopped firmware queue can still contain the old pointer and
    // a command waiting on PIPE. Reset178 verifies that exact snapshot
    // instead of pretending that the normal idle() check has passed.
    template<class Stopped>
    bool startStopped(unsigned rep,bool deferred,Stopped stopped,const unsigned &why){
        if(fault || !sync || !waitUs || !d || !q || !link || !ref || !m31 || !eud)
            return reject(1,mapping);
        if(parked || !stopped() || !laneReady())return reject(2,ownership);
        auto change=[&](unsigned step,Page p,unsigned mask,unsigned bits,unsigned expected=~0u){
            if(!stopped())return reject(step,lostIdle,why);
            return writeChecked(step,p,mask,bits,expected);
        };
        auto program=[&](unsigned step,const auto &seq){
            for(const auto &c:seq)
                if(!change(step++,reg(c.offset),c.mask,c.bits))return false;
            return true;
        };
        if(rep!=readyRepeater)return reject(3,repeaterState,rep);
        unsigned state=Photo243::phy(m31,sync);
        if(state!=readyPhy)return reject(4,phyState,state>>2);
        const unsigned cfg=d[448],saved=q[0x808/4],session=q[0x810/4];
        if(d[68]!=0x102004 || (cfg&7)!=5 || (saved&0x109) ||
           (session&0x10100000)!=0x10000000)return reject(5,unexpected);
        // Preflight all additional windows before changing clocks or speed.
        for(auto c:common){
            auto ptr=reg(c.offset);
            unsigned old=*ptr;
            sync();
            if(old==~0u || !powered() || *ptr!=old)return reject(6,unstable,c.offset);
        }
        // UsbConfigDxe a498..a4c4 enables both USB reference clocks before
        // selecting the route. Do not touch UFS (+0x54) or pulse live clocks.
        if(!refsOn()){
            unsigned usb3=ref[0x4c/4],usb2=ref[0x5c/4];
            if(usb3==~0u || usb2==~0u)return reject(usb3==~0u?7:8,unexpected);
            if(!(usb3&1) && !change(7,ref+0x4c/4,1,1,usb3))return false;
            if(!(usb2&1) && !change(8,ref+0x5c/4,1,1,usb2))return false;
            waitUs(1500);
        }
        if(!refsOn() || !laneReady() || Photo243::phy(m31,sync)!=readyPhy)
            return reject(9,ownership);
        if(!ss && !change(10,d+448,7,0,cfg))return false;
        if(!stopped())return reject(11,lostIdle,why);
        if(ss ? !program(11,superSpeed) : !switchUtmi(saved))return false;
        if(!program(16,common))return false;
        if(!laneReady() || (q[0x810/4]&0x10100000)!=0x10000000)
            return reject(27,ownership);
        // Dual-role startup must not generate a short connect/disconnect
        // pulse before selectSpeed. The bootloader has already deasserted
        // HS session valid. Withdraw any inherited SS indication only, and
        // let startPeripheral publish both indications after the reset.
        if(!deferred && !change(28,q+0x810/4,1u<<20,1u<<20,session))return false;
        unsigned check=sample(false,deferred);
        if(!stopped() || (check&(valid|complete))!=(valid|complete))return reject(29,finalState,check);
        if(deferred){
            if(q[0x810/4]!=session || !powered() || !refsOn())return reject(28,unstable);
            if(ss){
                const unsigned before=q[0x830/4];
                if(before==~0u || !(before&(1u<<24)))return reject(28,ownership);
                q[0x830/4]=before&~(1u<<24);sync();
                if(q[0x830/4]!=(before&~(1u<<24)))return reject(28,readback);
            }
            parked=true;
            if(!powered() || (q[0x810/4]&0x10100000u)!=0x10000000u)return reject(28,ownership);
        }
        return true;
    }
    bool finishReset(){
        if(fault || !idle(true) || !refsOn() || !laneReady())return reject(32,ownership);
        if(!apply(33,afterReset) || !update(44,d+448,7,ss?5u:0u))return false;
        return postResetIdle(45);
    }
};
}
