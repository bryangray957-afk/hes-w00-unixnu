// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include "HesRoleCore.h"
#include "HesConnectorInfo.h"
#include "HesHostPages.h"
#include "../dp/HesAltMode.h"
extern "C" {
unsigned hes_dp_state(unsigned);
void hes_typec_wait(unsigned);
bool hes_dp_link_update(unsigned,unsigned,bool);
bool hes_dp_link_end();
void hes_dp_link_history();
void hes_wcd_history();
void hes_dp_report();
int hes_host_ready(bool);
bool hes_host_start(volatile uint32_t *,unsigned,const hesusb::HostBinding *,unsigned *);
unsigned hes_dp_link_stage(unsigned);
void hes_usb_failed(const HesUsbStop *);
void hes_host_observe(volatile uint32_t *,unsigned *);
bool hes_host_stop();
int hes_usb_repeater(bool);
int hes_usb_dpdm(bool);
extern int hesUsbVmShift __asm__("_page_shift");
extern uint64_t hesUsbFirst __asm__("_first_avail_phys");
extern uint64_t hesUsbBase __asm__("_vm_first_phys");
extern uint64_t hesUsbEnd __asm__("_vm_last_phys");
int hesUsbManaged(unsigned) __asm__("_pmap_valid_page");
}
namespace hesusb {
struct HostMemory : hesufs::XnuPages {
    static void clean(uint64_t *table,size_t n){
        for(uintptr_t p=uintptr_t(table),end=p+n;p<end;p+=64)
            __asm__ volatile("dc cvac,%0"::"r"(p):"memory");
        __asm__ volatile("dsb sy":::"memory");
    }
};
inline void logRole(unsigned step,unsigned reason=0,unsigned extra=0){
    char line[96];
    snprintf(line,sizeof line,"MARK DAILY USBROLE %u %u %u %u",step,hes_typec_state(),reason,extra);
    hes_record(line);
}
// Emit the retained link history before a host or display worker gives
// up its own record path. Only protocol steps and counters are kept.
inline void flushLink(){
    hes_wcd_history();
    hes_dp_link_history();
    hes_dp_report();
}
// First failed ownership check of the role core, with the register
// values that were just tested. Only two 32-bit register windows plus
// the error code are journaled.
inline void logCore(const RoleCore &c,unsigned reason){
    char line[168];
    snprintf(line,sizeof line,
        "MARK DAILY USBCORE 15 %u %u %u %u %u %u %u %u %u %u %u %u",
        reason,c.failure,c.diagIso,c.diagGctl,c.diagSel,c.diagBranch,
        c.diagCmd,c.diagSts,c.diagGcc10,c.diagGcc11,c.diagGcc27,c.diagRef);
    hes_record(line);
}
template<class Memory> struct PortManager {
    using Device=EarlyUsb243<hesufs::XnuPages>;
    using Gate=hesufs::Usb152;
    using Page=volatile uint32_t *;
    inline static HostPages<Memory> pages{};
    RoleCore core;
    Page gr,attr,cb;
    Gate::Handoff handoff;
    bool superAllowed,hostAllowed;
    bool initialized=false,usb2=false;
    // Retain the event that caused exit independently from teardown.
    // The Mac can no longer drain EP0 once this port is quarantined.
    HesUsbStop lastStop{};
    bool drained=false;
    unsigned epoch=0;
    uintptr_t owner() const {return uintptr_t(&pages);}
    uint64_t epochValue=0;
    bool held(uintptr_t who,uint64_t generation,unsigned slot,unsigned sid,unsigned bank,unsigned asid){
        auto &r=Device::registry;
        return who==owner() && generation==epochValue && generation &&
            slot==3 && sid==0x40 && bank==3 && asid==3 && pages.published &&
            r.instance==uintptr_t(&r) && r.usb.provider==r.instance && r.usb.sid==0x40 &&
            r.usbBank==3 && !r.freePages[3] && r.gr0==gr && r.gr1==attr &&
            r.exclusive && r.coherent && !r.usbQuarantined && !r.owner &&
            r.ufs.active!=who && r.ufs.defaultDomain!=who && Device::state==2;
    }
    // UsbBank243 takes its own stable cookie when constructed.
    struct Lease {
        PortManager &port;
        uintptr_t owner() const {return port.owner();}
        uint64_t epoch() const {return port.epochValue;}
        bool held(uintptr_t id,uint64_t gen,unsigned s,unsigned sid,unsigned bank,unsigned asid){
            return port.held(id,gen,s,sid,bank,asid);
        }
        bool halted(){return port.core.halted();}
        bool halt(){return port.core.halt(port.drained);}
        bool waitUs(unsigned n){IODelay(n);return true;}
    };
    bool unplugged() const {
        return !jointCb && !Device::buffers[0] && !Device::buffers[1] &&
            !Device::registry.usbQuarantined && !Device::registry.freePages[3] &&
            Device::registry.usbBank==~0u && !Device::registry.exclusive &&
            __atomic_load_n(&Device::state,__ATOMIC_ACQUIRE)==2 && core.halted();
    }
    bool clean(){
        if(!unplugged())return false;
        JointTransition guard;
        return diskIO.held() && !jointCb && cb[0]==0xe0 && cb[22]==0x400 &&
            !cb[8] && !cb[9] && !cb[10] && !cb[11];
    }
    bool tune(bool allowSS){
        const bool requested=allowSS && superAllowed;
        bool ok=core.link.selectSpeed(core.b,requested);
        logRole(ok?1:2,core.link.error,(core.link.detail<<2)|(unsigned(core.link.reverse)<<1)|core.b.ss);
        return ok;
    }
    unsigned addressFault=0;
    bool clearAddress(){
        auto &b=core.b;
        auto &d=b.d;
        addressFault=0x1001;
        if(core.hostMode || !core.halted() || !b.powered() || !b.refsOn())return false;
        addressFault=0x1002;
        if((d[523]&0x400) || (d[527]&0x400) || (d[128]>>31) || (d[176]>>31))
            return false;
        // A late PHY suspend request may survive RUN_STOP or CSFTRST.
        // Only the halted UDC can release it, with all four endpoints
        // inactive and the old event ring already gone.
        addressFault=0x1003;
        if(b.parked && (!core.link.set(b,d+128,0x140,0) ||
                        !core.link.set(b,d+176,0x08020000,0)))return false;
        addressFault=0x1004;
        if(!core.halted() || !b.releaseReady())return false;
        addressFault=0x1005;
        const unsigned cfg=d[448];
        if(cfg==~0u)return false;
        if(cfg&0x3f8u){d[448]=cfg&~0x3f8u;b.sync();}
        if(!b.postResetIdle(46)){
            addressFault=0x2000|(b.fault&4095);
            return false;
        }
        addressFault=0;
        return true;
    }
    unsigned parkPort(){
        // The controller can be clean while the last CC indication is
        // still active. Withdraw VBUS before releasing the combo lanes.
        if(!clean() || !core.b.deviceSession(false))return 0xe60b1000;
        if(!clearAddress())return 0xe60b0000|addressFault;
        // clearAddress has checked a parked HS-only port already. There
        // is no SS lease to return or receiver to qualify in that case.
        if(!core.b.ss)return 0;
        if(!tune(false)){
            if(core.link.error==Qmp::Handoff && core.link.detail==14 && core.b.fault)
                return 0xe60b2000|(core.b.fault&4095);
            return 0xe60b3000|((core.link.error&15)<<8)|(core.link.detail&255);
        }
        return 0;
    }
    bool quarantine(unsigned reason){
        Device::registry.usbQuarantined=true;
        __atomic_store_n(&Device::state,3u,__ATOMIC_RELEASE);
        // Keep the first controller fault. If no register check failed,
        // distinguish a mapper fault from a service or PHY drain failure
        // even on a port that can no longer export its diagnostic ring.
        if(!core.failure){
            if(reason==5 && pages.fault())core.fail(0x300u|(pages.fault()&255u));
            else core.fail(0x200u|(reason&255u));
        }
        if(core.failure)logCore(core,reason);
        lastStop.result=reason==11?0xe60f0002u:0xe60a0000u|core.failure;
        lastStop.reset=core.resetStep;
        lastStop.checks=core.diagIso;
        hes_usb_failed(&lastStop);
        logRole(9,reason,core.failure);
        return false;
    }
    bool finishSignals(){
        // Restore both independent paths, even if the first failed.
        int mux=hes_usb_dpdm(false);
        int rep=hes_usb_repeater(false);
        if(mux || rep)logRole(13,unsigned(-mux),unsigned(-rep));
        return !mux && !rep;
    }
    // Resolve the stock family before allocating any DMA pages or
    // changing a PHY. If the cable arrives at boot, driver matching and
    // the kext loader can lag UCSI. Retry only "not loaded yet". A class
    // mismatch, a real controller or an interrupted attach is terminal.
    bool waitHost(unsigned expected,unsigned &watch){
        watch=0;
        for(unsigned i=0;i<=320 && hes_typec_state()==expected;++i){
            const bool ask=i==0 || i==20 || i==100 || i==240;
            const int ready=hes_host_ready(ask);
            if(ready!=0)return ready>0 && hes_typec_state()==expected;
            // A display-only fallback should not wait for late desktop
            // services. Give a dock two seconds after HPD at most.
            if(i==320)break;
            if(i>=20 && hesdp::Alt::connected(hes_dp_state(expected))){
                watch=i;
                break;
            }
            IOSleep(100);
        }
        return false;
    }
    bool runHost(unsigned expected){
        drained=false;
        lastStop={};
        lastStop.previous=expected&7u;
        lastStop.cause=8; // setup before the host service
        auto &r=Device::registry;
        if(!clean() || !clearAddress())return quarantine(1);
        if(!core.host || hes_host_ready(false)!=1){logRole(3);return true;}
        if(hes_typec_state()!=expected)return true;
        const unsigned shift=unsigned(hesUsbVmShift);
        const uint64_t low=hesUsbFirst,high=hesUsbEnd;
        if(low<hesUsbBase || low>=high || !pages.prepare(low,high,shift)){
            logRole(4,shift,pages.used);pages.release();return true;
        }
        if(hes_typec_state()!=expected){pages.release();return true;}
        const int rep=hes_usb_repeater(true);
        if(rep){
            logRole(5,unsigned(-rep));pages.release();
            return finishSignals() || quarantine(2);
        }
        const int mux=hes_usb_dpdm(true);
        if(mux)logRole(12,unsigned(-mux));
        // A busy shared bus leaves the known boot DPDM route alone.
        // Other muxes or writes with an uncertain result veto this attach.
        if(mux<-1 || hes_typec_state()!=expected){
            pages.release();
            return finishSignals() || quarantine(10);
        }
        // Pin C/E gives all four lanes to DP. D/F keeps one USB3
        // pair in each direction. HPD changes alone never stop xHCI.
        const unsigned mode=hes_dp_state(expected);
        if(!tune(hesdp::Alt::lanes(mode)!=4) || !core.resetDevice()){
            pages.release();(void)finishSignals();return quarantine(3);
        }
        const uint64_t previousMask=r.mask;
        r.mask=decltype(pages)::ceiling-1;
        r.exclusive=r.coherent=r.quiescent=true;r.freePages[3]=cb;
        auto reserve=[&](){
            JointTransition guard;
            return !jointCb && diskIO.held() && !Gate::missing(r,cb) &&
                Gate::reserve(r,handoff,[&](){return core.halted();})==Gate::complete;
        };
        if(!reserve()){
            r.freePages[3]=nullptr;r.exclusive=false;
            pages.release();
            r.mask=previousMask;
            if(!finishSignals() || r.usbQuarantined)return quarantine(4);
            logRole(6);return true;
        }
        r.freePages[3]=nullptr;r.usbBank=3;
        ++epochValue;
        Lease lease{*this};
        UsbBank243<Lease> bank(lease,gr,attr,cb);
        const uint64_t root=pages.root();
        bool released=true;
        bool attached=bank.attach(owner(),epochValue,root);
        logRole(7,bank.step,pages.used);
        if(attached && hes_typec_state()==expected && core.enter()){
            r.quiescent=false;
            using Sync=typename UsbBank243<Lease>::LiveSync;
            Sync sync{bank};
            const HostBinding binding{
                &sync,
                [](void *arg,const HostRequest &request,uint64_t &bus,uint64_t &length){
                    return pages.map(request,bus,length,[](unsigned pn){return hesUsbManaged(pn)!=0;},
                                     *static_cast<Sync *>(arg));
                },
                [](void *arg,uintptr_t md,uintptr_t command,uint64_t bus,uint64_t length){
                    return pages.unmap(md,command,bus,length,*static_cast<Sync *>(arg));
                },
                [](void *,uint64_t bus){return pages.physical(bus);}
            };
            if(!bank.current(owner(),epochValue,root))lastStop.cause=6;
            else if(!hes_host_start(core.host,expected,&binding,&lastStop.start)){
                lastStop.cause=hes_typec_state()!=expected?2:1;
            }else{
                unsigned last[2]={~0u,~0u},pass=0;
                for(;;){
                    if(pages.fault()){lastStop.cause=5;break;}
                    if(hes_typec_state()!=expected){lastStop.cause=2;break;}
                    if(!core.isHost()){lastStop.cause=4;break;}
                    if(!bank.current(owner(),epochValue,root)){lastStop.cause=6;break;}
                    // Only share a dual-mode bank initialized by this worker.
                    if((!core.b.ss || core.b.comboOwned) &&
                       !hes_dp_link_update(expected,hes_dp_state(expected),core.b.ss)){
                        lastStop.cause=3;break;
                    }
                    if(hes_typec_state()!=expected){lastStop.cause=2;break;}
                    if(pass++%10==0)hes_host_observe(core.host,last);
                    IOSleep(50);
                }
            }
            lastStop.next=hes_typec_state()&7u;
            lastStop.display=hes_dp_link_stage(expected);
            // A failed live invalidate must stop the schedule even with
            // the cable still present. Never touch a foreign controller.
            if(pages.fault() && held(owner(),epochValue,3,0x40,3,3))
                (void)core.suspendSchedule();
            released=hes_dp_link_end();
            flushLink();
            // stop() disconnects the mapper even when the tree is busy.
            // Never reuse tables on an incomplete DMA retirement.
            const bool stopped=hes_host_stop();
            if(!stopped || pages.fault() || pages.nleases || pages.mapped){
                if(held(owner(),epochValue,3,0x40,3,3) && !core.halted())
                    (void)core.suspendSchedule();
                return quarantine(5);
            }
            // A previously reset xHC may skip the redundant HCRST only
            // while our bank still matches, after synchronous service,
            // IRQ and mapper retirement. Leave all other cases strict.
            drained=bank.current(owner(),epochValue,root) && !pages.fault();
        }
        if(!bank.haltDetachInvalidate(owner(),epochValue,root))return quarantine(6);
        // No context references these pages now. Recover only the HES
        // device role, never reset or reassign any other SID.
        pages.release();
        r.mask=previousMask;
        // Even on a display drain timeout the host has stopped and its
        // translations are gone. Do not recycle or reset a live DP PHY.
        if(!released)return quarantine(10);
        const bool left=core.leave();
        if(!finishSignals() || !left)return quarantine(7);
        r.quiescent=true;r.usbBank=~0u;r.freePages[3]=cb;
        if(!reserve())return quarantine(8);
        r.freePages[3]=nullptr;r.exclusive=false;
        logRole(8,core.failure,attached);
        core.failure=0;
        return clean() || quarantine(9);
    }
    // First boot still goes through Usb151 and the original reservation.
    // Each subsequent attach starts with a new EP0 queue and fresh tables.
    template<class Run,class Exclusive> unsigned work(Run run,Exclusive exclusive){
        unsigned result=run();
        for(;;){
            if((result&0xffff0000u)!=0xe6060000u || !initialized || !clean())return result;
            unsigned state=hes_typec_state();
            Role role=roleOf(state);
            unsigned reason=(result>>8)&255;
            if(parkGadget(role)){
                unsigned watch=0;
                if(role==Role::Host){
                    IOSleep(50);
                    if(hes_typec_state()==state && hostAllowed && exclusive()){
                        if(waitHost(state,watch)){
                            if(exclusive() && !runHost(state))return 0xe60a0000|core.failure;
                        }else logRole(3);
                    }
                }
                if(unsigned err=parkPort())return err;
                if((role==Role::Host || role==Role::Display) &&
                   hes_typec_state()==state && hes_dp_state(state)){
                    // Direct DP cable or a dock whose USB host could not
                    // attach. No USB resources are needed for a DP stream.
                    // DWC3 has no owner here. The DP driver controls
                    // DP_COM. Reset the gadget only on a new USB attach.
                    if(!clean() || !exclusive() || !core.b.parked || core.b.ss ||
                       !core.b.refsOn() || !core.b.laneReady() || !core.b.idle())
                        return 0xe60f0001;
                    // If the dock was already connected at boot, HPD can
                    // precede the xHCI family. Keep servicing DP while we
                    // finish the same bounded wait, with no DMA ownership.
                    // Never restart a real or failed host on this cable.
                    unsigned pass=0;
                    bool upgrade=false;
                    while(hes_typec_state()==state){
                        if(!hes_dp_link_update(state,hes_dp_state(state),false))break;
                        if(watch && ++pass==10 && hes_typec_state()==state){
                            pass=0;
                            const unsigned old=watch;
                            watch+=5; // half a second, in 100 ms units
                            const bool ask=(old<100 && watch>=100) || (old<240 && watch>=240);
                            const int ready=hes_host_ready(ask);
                            if(ready>0){upgrade=true;break;}
                            if(ready<0 || watch>=320)watch=0;
                        }
                        IOSleep(50);
                    }
                    // No QMP reset, DPDM change or xHCI setup until the DP
                    // audio, scanout and AUX owners have all drained.
                    lastStop={};
                    lastStop.cause=3;
                    lastStop.display=hes_dp_link_stage(state);
                    lastStop.previous=state&7u;lastStop.next=hes_typec_state()&7u;
                    const bool ended=hes_dp_link_end();
                    flushLink();
                    if(!ended){quarantine(11);return 0xe60f0002;}
                    if(upgrade && hes_typec_state()==state){
                        logRole(14,watch);
                        continue;
                    }
                }
                while(hes_typec_state()==state)hes_typec_wait(state);
                state=hes_typec_state();
                role=roleOf(state);
                usb2=false;
            }else if(reason!=0x63){
                // First failed SS enumeration falls back to the working
                // USB2 control queue for this cable generation.
                if(core.b.ss){usb2=true;logRole(10,reason,Device::lastEvent);}
                else{
                    logRole(11,reason,Device::lastEvent);
                    for(unsigned i=0;i<20 && state==hes_typec_state();i++)IOSleep(100);
                }
            }
            if(!clean() || !exclusive())return 0xe60c0000;
            if(parkGadget(role))continue;
            IOSleep(35);
            unsigned old=2;
            if(!__atomic_compare_exchange_n(&Device::state,&old,0u,false,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE))
                return 0xe60d0000;
            result=run();
        }
    }
};
using DualRole=PortManager<HostMemory>;
}
