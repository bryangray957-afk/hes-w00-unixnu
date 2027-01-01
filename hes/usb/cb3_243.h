#pragma once
#include "preflight172.h"
#include "../ufs/context-io.h"
#include "../ufs/tlb.h"
#include "../ufs/routes.h"

namespace hesusb {
// The provider holds the exclusive stream, slot, bank and ASID lock for
// the entire session, including retries. No ownership inferred from MMIO.
template<class Provider> class UsbBank243 : private hesufs::ContextIO {
    Provider &p;
    volatile uint32_t *gr;
    uintptr_t id;
    uint64_t gen,root=0;
    hesufs::Inventory inv{};
    uint32_t old2=0,oldMA=0,oldMB=0,oldAttr=0,tcr2=0;
    bool bound=false,dirty=false,live=false;
    static constexpr uint64_t tag=3ULL<<48;
    static constexpr unsigned smr=515,s2cr=771;
    static void barrier(){
#if defined(__aarch64__)
        __asm__ volatile("dsb sy" ::: "memory");
#else
        __atomic_thread_fence(__ATOMIC_SEQ_CST);
#endif
    }
    bool route(bool on){
        barrier();
        auto read=[&](unsigned off){return gr[off/4];};
        // Attach and detach take full snapshots. While the lease is live
        // compare all 116 slots against the original active snapshot instead
        // of silently replacing it on each EP0 parameter access.
        auto r=on && inv.match[3]==0x80000040 ?
#ifdef HES_TOUCH_GPI
            hesUsbGpiAudit(inv,read)
#else
            inv.comparePinned(read)
#endif
            : inv.inspect(read,true);
        if(r.errors || r.changed || r.bankZero!=1 || r.ufsMatches!=1 || r.ufsRoute)return false;
        for(unsigned i=0;i<116;i++)
            if(i!=3 && (inv.match[i]>>31) && (inv.route[i]&0x300ff)==3)return false;
        return on ? r.distinct(0) && r.usbRoute==3 && gr[smr]==0x80000040 && gr[s2cr]==3 :
            !r.usbMatches && gr[smr]==0x40 && gr[s2cr]==0x20003;
    }
    bool configured(){
        return readGr1(12)==0x1f300 && readGr1(0x80c)==1 && contextRead(0x10)==tcr2 &&
            contextRead(0x30)==0x803518 && readContext64(0x20)==(tag|root) &&
            readContext64(0x28)==tag && contextRead(0x38)==0xf404ff44 && !contextRead(0x3c);
    }
public:
    UsbBank243(Provider &provider,volatile uint32_t *g,volatile uint32_t *a,volatile uint32_t *c)
        :p(provider),gr(g),id(p.owner()),gen(p.epoch()){
        bound=g && g!=a && g!=c && !(uintptr_t(g)&4095) && bindPages(3,a,c);
    }
    uintptr_t owner()const{return id;}
    uint64_t epoch()const{return gen;}
    bool held(uintptr_t who,uint64_t e){
        return bound && id && gen && who==id && e==gen && p.held(id,gen,3,0x40,3,3);
    }
    bool available(uintptr_t who,uint64_t e,uint64_t pa){
        return held(who,e) && p.available(id,gen,pa);
    }
private:
    template<class IO> friend bool hesufs::syncAsid(IO &,unsigned);
    using ContextIO::contextRead;
    using ContextIO::contextWrite;
    bool contextOwned(unsigned asid){
        return asid==3 && held(id,gen) && gr[smr]==0x40 && gr[s2cr]==0x20003;
    }
    bool waitUs(unsigned n){return p.waitUs(n);}
public:
    // The running host can revoke only its own live ASID. The detached
    // contextOwned() above deliberately has the opposite SMR/S2CR state.
    // Never call route() here: its inventory belongs to the role thread.
    struct LiveSync {
        UsbBank243 &bank;
        bool valid(){
            return bank.live && bank.held(bank.id,bank.gen) && bank.gr[smr]==0x80000040 &&
                bank.gr[s2cr]==3 && bank.configured() && validControl(bank.observed) &&
                bank.contextRead(0)==bank.observed && !(bank.faultStatus()&~0x600u);
        }
        bool contextOwned(unsigned asid){return asid==3 && valid();}
        bool waitUs(unsigned n){return bank.waitUs(n);}
        void contextWrite(unsigned off,uint32_t v){bank.contextWrite(off,v);}
        uint32_t contextRead(unsigned off){return bank.contextRead(off);}
        void tlbInvalidateLeaf(uint64_t value){bank.tlbInvalidateLeaf(value);}
        void contextFence(){bank.contextFence();}
        bool revoke(uint64_t bus,uint64_t bytes){
            const hesufs::TlbRange range{bus,size_t(bytes)};
            return hesufs::syncAsidPages(*this,3,&range,1,16);
        }
    };
    bool current(uintptr_t who,uint64_t e,uint64_t pa){
        return live && pa==root && held(who,e) && route(true) && configured() &&
            validControl(observed) && contextRead(0)==observed && !(faultStatus()&~0x600u);
    }
    // Dedicated polled S1 context. Request the Linux S1 attributes but
    // no IRQ or stalled faults. Never relax M, CFRE or little endian.
    static constexpr unsigned request=0x1027;
    static constexpr bool validControl(unsigned v){
        return v==0x21 || v==0x27 || v==0x1021 || v==request;
    }
    unsigned step=0,observed=0,second=0,detachStep=0;
    bool attach(uintptr_t who,uint64_t e,uint64_t pa){
        step=1;
        if(root || !held(who,e) || !p.halted() || !route(false) || contextRead(0)!=0xe0 ||
           readGr1(12)!=0x100ff || contextRead(0x30) || readContext64(0x20) ||
           readContext64(0x28) || faultStatus()!=0x400 || contextRead(0x7f4) ||
           !publishTables(pa))return false;
        old2=contextRead(0x10);oldMA=contextRead(0x38);oldMB=contextRead(0x3c);
        oldAttr=readGr1(0x80c);
        if(old2==~0u || oldMA==~0u || oldMB==~0u || oldAttr==~0u || !contextOwned(3))return false;
        step=2;root=pa;dirty=true;
        writeGr1(0x80c,1);writeGr1(12,0x1f300);
        contextWrite(0x10,0x38011);contextWrite(0x30,0x803518);
        writeContext64(0x20,tag|root);writeContext64(0x28,tag);
        contextWrite(0x38,0xf404ff44);contextWrite(0x3c,0);
        tcr2=contextRead(0x10);
        if((tcr2!=0x38011 && !(old2==0x60 && tcr2==0x38071)) ||
           !configured() || !hesufs::syncAsid(*this,3) || !p.halted())return false;
        step=0x30;contextWrite(0,request);
        observed=contextRead(0);second=contextRead(0);
        if(!validControl(observed) || observed!=second)return false;
        step=0x31;if(!configured())return false;
        step=0x32;if(!route(false))return false;
        step=0x33;if(!held(id,gen))return false;
        step=0x34;if((faultStatus()&~0x600u) || !p.halted())return false;
#ifdef HES_JOINT_USB
        JointTransition lock;
        if(jointCb || !jointMapped || !diskIO.held())return false;
#endif
        step=4;gr[s2cr]=3;barrier();
        if(gr[s2cr]!=3 || gr[smr]!=0x40)return false;
        gr[smr]=0x80000040;barrier();
        step=5;live=true;
#ifdef HES_JOINT_USB
        if(!current(id,gen,root))return false;
        jointInventory=hesOccupancy.inv;
        jointInventory.match[3]=0x80000040;
        jointInventory.route[3]=3;
        jointControl=observed;
        jointLo=uint32_t(root);
        jointHi=uint32_t((tag|root)>>32);
        jointCb=jointMapped;
        return jointCb && diskIO.held();
#else
        return current(id,gen,root);
#endif
    }
    bool ack(uintptr_t who,uint64_t e,unsigned n){
        return n==4 && current(who,e,root) && p.ack(id,gen,n);
    }
    bool haltDetachInvalidate(uintptr_t who,uint64_t e,uint64_t pa){
        detachStep=0x10;
        if(!dirty)return !root;
        if(pa!=root || !held(who,e))return false;
        detachStep=0x11;
        if(!p.halt() || !p.halted() || !held(who,e))return false;
        detachStep=0x12;
#ifdef HES_JOINT_USB
        JointTransition lock;
        if(jointCb && (!live || jointCb!=jointMapped || jointControl!=observed ||
                      jointLo!=uint32_t(root) || jointHi!=uint32_t((tag|root)>>32)))return false;
#endif
        detachStep=0x13;
        if(gr[smr]==0x80000040 && gr[s2cr]==3 && live){gr[smr]=0x40;barrier();}
        if(gr[smr]!=0x40)return false;
        live=false;
        if(gr[s2cr]==3){gr[s2cr]=0x20003;barrier();}
        detachStep=0x14;
        if(!route(false) || !contextOwned(3))return false;
#ifdef HES_JOINT_USB
        // Only retire the shared snapshot once the physical route is gone.
        // Even a failed invalidation now leaves UFS independent of CB3.
        jointCb=nullptr;
#endif
        detachStep=0x15;
        if(contextRead(0x7f4) || !hesufs::syncAsid(*this,3))return false;
        detachStep=0x16;
        contextWrite(0,0xe0);
        if(contextRead(0)!=0xe0)return false;
        detachStep=0x17;
        writeContext64(0x20,0);writeContext64(0x28,0);
        contextWrite(0x30,0);contextWrite(0x10,old2);
        contextWrite(0x38,oldMA);contextWrite(0x3c,oldMB);
        writeGr1(12,0x100ff);writeGr1(0x80c,oldAttr);
        if(readContext64(0x20) || readContext64(0x28) || contextRead(0x30) ||
           contextRead(0x10)!=old2 || contextRead(0x38)!=oldMA || contextRead(0x3c)!=oldMB ||
           readGr1(12)!=0x100ff || readGr1(0x80c)!=oldAttr || !contextOwned(3))return false;
        detachStep=0;dirty=false;return true;
    }
};
}

#include "xdci_setup243.h"
#include "../ufs/platform192.h"
namespace hesusb {
// Caller owns DWC3 and its interrupt consumer under the same platform
// lock. Only use an empty ring on a stopped controller. Never adopt a
// native XDCI event address or acknowledge another consumer's batch.
class SetupPort243 {
    hesufs::Registry &r;
    const uintptr_t instance,id;
    const uint64_t generation;
    hesufs::Platform192::Held verify;
    volatile uint32_t *d;
    bool (*delay)(unsigned);
    bool armed=false;
    unsigned stopStep=0;
#ifdef HES_USB_DUAL_ROLE
    bool blocked=false;
    unsigned recovered=0;
#endif
    bool stopError(unsigned why){stopStep=why;return false;}
    static void fence(){
#if defined(__aarch64__)
        __asm__ volatile("dsb sy" ::: "memory");
#else
        __atomic_thread_fence(__ATOMIC_SEQ_CST);
#endif
    }
    bool owns(){return held(id,generation,3,64,3,3);}
    bool ring(){
        return armed && d[256]==XdciSetup243::io.events && !d[257] && d[258]==0x80001000;
    }
public:
    SetupPort243(hesufs::Registry &registry,uintptr_t domain,uint64_t epoch,
                 hesufs::Platform192::Held check,volatile uint32_t *dwc,bool (*wait)(unsigned))
        :r(registry),instance(r.instance),id(domain),generation(epoch),verify(check),d(dwc),delay(wait){}
    SetupPort243(const SetupPort243&)=delete;
    uintptr_t owner(){return id;}
    uint64_t epoch(){return generation;}
    bool held(uintptr_t who,uint64_t e,unsigned slot,unsigned sid,unsigned cb,unsigned asid){
        return d && !(uintptr_t(d)&4095) && delay && verify && instance && id && generation &&
            who==id && e==generation && slot==3 && sid==64 && cb==3 && asid==3 &&
            r.instance==instance && r.exclusive && r.coherent && !r.usbQuarantined &&
            r.usbBank==3 && !r.freePages[3] && r.usb.provider==instance && r.usb.sid==64 &&
            r.ufs.active!=id && r.ufs.defaultDomain!=id && r.mask>=hesufs::Usb152::lastUsbByte &&
            verify(instance,id,e,slot,sid,cb,asid) && d[72]==0x33313130;
    }
    bool available(uintptr_t who,uint64_t e,uint64_t pa){
        return who==id && e==generation && owns() && r.pageAvailable && r.pageAvailable(id,pa);
    }
    bool waitUs(unsigned n){return owns() && delay(n);}
    bool halted(){
        return owns() && !(d[449]&0xc0000000) && (d[451]&(1u<<22)) &&
            !(d[515]&0x400) && !(d[519]&0x400) && !d[259] &&
#ifdef HES_USB_BULK
            !(d[523]&0x400) && !(d[527]&0x400) &&
#endif
            (armed ? ring() : (!d[256] && !d[257] && Preflight172::disabledSize(d[258])));
    }
    bool arm(){
        if(armed || !halted() || d[450] || d[456])return false;
        armed=true;
        d[256]=XdciSetup243::io.events;fence();
#ifdef HES_USB_DUAL_ROLE
        d[257]=0;fence();
#endif
        d[258]=0x80001000;fence();
        return halted();
    }
    unsigned pending(){
        if(!owns() || !ring())return ~0u;
        unsigned count=d[259];fence();return count;
    }
    bool ack(uintptr_t who,uint64_t e,unsigned n){
        if(who!=id || e!=generation || n!=4 || pending()!=4)return false;
        d[259]=4;fence();return true;
    }
    bool consume(unsigned count){
        if(!count || (count&3) || count>4096)return false;
        auto n=pending();
        if(n<count || n>4096 || (n&3))return false;
        fence();d[259]=count;fence();return true;
    }
    unsigned haltResult()const{return stopStep;}
#ifdef HES_USB_DUAL_ROLE
private:
    // HES-W00 .117 dwc3_event_buffers_cleanup, including the disabled
    // INTMASK state. Never touch a foreign ring or release the CB3 lease
    // on the strength of a cleared CSFTRST bit alone.
    template<class Current> bool cleanupRing(unsigned lo,unsigned size,Current current){
        constexpr unsigned mask=1u<<31;
        auto stopped=[&](){
            return armed && owns() && current() && (d[68]&0x3800)==0x2000 &&
                !(d[449]&0xc0000000u) && d[451]!=~0u && (d[451]&(1u<<22)) &&
                !d[450] && !d[456] && !(d[515]&0x400) && !(d[519]&0x400) &&
                !(d[523]&0x400) && !(d[527]&0x400);
        };
        if((lo && lo!=XdciSetup243::io.events) || (size&~(mask|4096u)) ||
           !stopped() || d[256]!=lo || d[257] || d[258]!=size)return false;
        d[256]=0;fence();
        d[257]=0;fence();
        d[258]=mask;fence();
        // Only acknowledge bytes the controller still reports after masking.
        // Never access event memory through a stale reset address.
        for(unsigned i=0;i<=50;++i){
            if(!stopped() || d[256] || d[257] || d[258]!=mask)return false;
            const unsigned n=d[259];fence();
            if(!n){
                if(!stopped() || d[256] || d[257] || d[258]!=mask || d[259])return false;
                armed=false;
                return halted();
            }
            if((n&3) || n>4096 || i==50 || d[259]!=n)return false;
            d[259]=n;fence();
            if(d[259] && !waitUs(1000))return false;
        }
        return false;
    }
public:
#endif
    bool halt(unsigned grace=2000){
#ifdef HES_USB_DUAL_ROLE
        if(blocked)return false;
#else
        (void)grace;
#endif
        stopStep=0;
        if(!owns())return stopError(1);
        if(!armed)return halted() || stopError(2);
        if(!ring() || (d[449]&0x40000000))return stopError(3);
#ifdef HES_USB_DUAL_ROLE
        // DWC3 gadget run/stop on a negotiated HS link may outlive the
        // first 10 ms, especially when the next role has already arrived.
        // Keep EP0's ring mapped and DEVTEN active through DEVCTRLHLT.
        // Keep the HES USB2 PHY awake through the role handoff, as in
        // Usbfn's post-reset setup. The next owner checks both bits.
        const unsigned old=d[128],sleep=old&0x140u;
        if(old&0x80000000u)return stopError(4);
        if(sleep){
            d[128]=old&~sleep;fence();
            if(!owns() || !ring() || d[128]!=(old&~sleep))return stopError(4);
        }
        // The link state change request is a command, never replay it.
        const unsigned run=d[449];
        d[449]=run&0x7ffffe1fu;
        fence();
        // .117 dwc3_gadget_run_stop polls at 1-2 ms, at most 2000 times.
        const unsigned attempts=grace;
#else
        d[449]=d[449]&0x7fffffff;fence();
        constexpr unsigned attempts=1000;
#endif
        for(unsigned i=0;i<=attempts;i++){
            auto n=pending();
            if(n && !consume(n))return stopError(5);
            if(halted()){
#ifdef HES_USB_DUAL_ROLE
                // A late event could be coalesced with the initial halt.
                // Require a second stable, drained sample before unmapping.
                fence();
                if(!halted()){
                    if(i>=attempts || !waitUs(1000))return stopError(8);
                    continue;
                }
                if(d[128]!=(old&~sleep))return stopError(4);
#endif
                d[450]=0;d[456]=0;fence();
                if(d[450] || d[456] || !halted())return stopError(9);
#ifdef HES_USB_DUAL_ROLE
                return cleanupRing(XdciSetup243::io.events,0x80001000u,[](){return true;}) ||
                    stopError(10);
#else
                d[258]=0;fence();d[256]=0;fence();
                armed=false;return halted() || stopError(10);
#endif
            }
            if(i>=attempts)break;
#ifdef HES_USB_DUAL_ROLE
            if(!waitUs(1000))return stopError(6);
#else
            if(!waitUs(10u))return stopError(6);
#endif
        }
        return stopError(!(d[451]&(1u<<22))?7u:8u);
    }
#ifdef HES_USB_DUAL_ROLE
    unsigned recovery()const{return recovered;}
    // i96QAL E6106318. CSFTRST can reset GEVNTADRLO, GEVNTSIZ.SIZE
    // and INTMASK independently. The last pre-reset sample proved that
    // this session owned an empty 4 KiB ring. Never accept another DMA
    // address or size, and never follow a reset pointer.
    template<class Current> bool resetRing(Stock243 &b,Current current){
        constexpr uint32_t mask=1u<<31,bytes=4096,base=XdciSetup243::io.events;
        auto owner=[&](){
            return armed && owns() && current() && b.parked && b.powered() &&
                b.refsOn() && (d[68]&0x3800)==0x2000 && !(d[449]&0xc0000000u) &&
                d[451]!=~0u;
        };
        auto stopped=[&](){
            return (d[451]&(1u<<22)) && !(d[515]&0x400) && !(d[519]&0x400) &&
                !(d[523]&0x400) && !(d[527]&0x400);
        };
        for(unsigned i=0;i<=50;++i){
            fence();
            if(!owner())return stopError(0x1c);
            const unsigned lo=d[256],size=d[258],count=d[259];
            if(d[257] || (lo && lo!=base))return stopError(0x18);
            if(size&~(mask|bytes))return stopError(0x1e);
            if((count&3) || count>bytes)return stopError(0x1f);
            fence();
            if(!owner() || d[256]!=lo || d[257] || d[258]!=size)return stopError(0x18);
            if(count){
                // A stale event can block DEVCTRLHLT. Acknowledge only
                // this queue's stable byte count, without reading the DMA.
                if(d[259]==count){d[259]=count;fence();}
            }else if(stopped()){
                fence();
                if(!owner())return stopError(0x1c);
                if(!stopped() || d[259])continue;
                if(d[256]!=lo || d[257] || d[258]!=size)return stopError(0x18);
                d[450]=0;d[456]=0;fence();
                return cleanupRing(lo,size,owner) || stopError(0x1a);
            }
            if(i==50 || !waitUs(1000))return stopError(count?0x1f:0x19);
        }
        return stopError(0x19);
    }
    // Only the owner of the still-pinned device event ring may reset
    // DCTL. Neither an active endpoint command nor a foreign queue can
    // be recovered by discarding or replacing its DMA mappings.
    template<class Current> bool finishDevice(Stock243 &b,Current current){
        if(!armed)return halted() || stopError(2);
        if(b.d!=d || !owns() || !ring() || !current() || !b.deviceSession(false))
            return stopError(0xb);
        // A restart attempt may have failed a transient precondition
        // before RUN_STOP was touched. Retry after the ownership checks
        // above. Never replay a timed-out halt or a partial ring cleanup.
        if((stopStep<=4 || (stopStep<=8 && halted())) && halt())return true;
        if(stopStep!=7)return false;
        // yRhQQY E6106307: a cable may leave the USB31 device in U3
        // indefinitely after RUN_STOP is already clear. Do one device
        // soft reset with both PHY clocks up, never a bus or port reset.
        // No repeated run/stop, no clearing the ring before a real halt.
        if(!owns() || !current() || !ring() || !b.parked || !b.powered() ||
           !b.refsOn() || d[259] || (d[68]&0x3800)!=0x2000 ||
           (d[449]&0xc0000000u) || d[451]==~0u ||
           (d[128]&0x80000140u) || (d[176]&0x80000000u) ||
           (d[515]&0x400) || (d[519]&0x400) ||
           (d[523]&0x400) || (d[527]&0x400))return stopError(0xc);
        if(d[451]&(1u<<22))return halt(1);
        recovered=1+((d[451]>>18)&15);
        d[176]=d[176]&~0x08020000u;fence();
        if(!owns() || !ring() || (d[176]&0x88020000u) || !current())return stopError(0xd);
        d[449]=(d[449]&~(0x80080000u|(15u<<5)))|(1u<<30);fence();
        // DWC_usb31 >=1.90a can need >50ms for clock synchronization.
        // Earlier revisions require an additional 50 ms after CSFTRST.
        for(unsigned i=0;d[449]&(1u<<30);++i){
            if(i==10 || !waitUs(20000))return stopError(0xe);
            fence();
        }
        if(!waitUs(50000) || !owns() || !current() || !b.powered() ||
           (d[449]&0xc0000000u) || (d[68]&0x3800)!=0x2000)return stopError(0xf);
        fence();
        if(!ring() && !resetRing(b,current))return false;
        if(!halt(50))return stopError(0x1b);
        // Some revisions reset the PHY suspend policy with DCTL, even
        // when the event ring itself disappears. Both paths must leave
        // a clocked, idle device before handing the lanes to DP/xHCI.
        if(!current() || !halted() || !b.powered() || !b.refsOn() ||
           (d[128]&0x80000000u) || (d[176]&0x80000000u))return stopError(0x1c);
        if(d[128]&0x140u){d[128]=d[128]&~0x140u;fence();}
        if(d[176]&0x08020000u){d[176]=d[176]&~0x08020000u;fence();}
        if(!current() || !halted() || (d[128]&0x80000140u) ||
           (d[176]&0x88020000u) || !b.releaseReady())return stopError(0x1d);
        return true;
    }
    template<class Current> void retire(Stock243 &b,Current current){
        blocked=!finishDevice(b,current);
    }
#endif
};
}

namespace hesusb {
// Persistent storage owned by the platform. Keep the external grant across
// callbacks. On teardown failure retry close on this same object.
template<class Kernel> class SetupSession243 {
    using Gate=hesufs::Usb152;
    using Transfer=XdciSetup243;
    hesufs::Registry &r;
    volatile uint32_t *g,*a,*c;
    hesufs::Platform192::Held verify;
    uintptr_t instance,id;
    uint64_t gen;
    Gate::Handoff h;
    SetupPort243 port;
    UsbBank243<SetupPort243> bank;
#ifdef HES_USB_BULK
    SetupDomain243<Kernel,true> dma;
#else
    SetupDomain243<Kernel> dma;
#endif
    bool attempted=false,reserved=false,ready=false,stopped=false;
    unsigned closeStep=0;
    bool authorized(){
        return id && gen && instance && r.instance==instance && r.gr0==g && r.gr1==a &&
            verify && verify(instance,id,gen,3,64,3,3);
    }
public:
    SetupSession243(hesufs::Registry &registry,uintptr_t owner,uint64_t epoch,
                    hesufs::Platform192::Held held,Gate::Handoff handoff,
                    volatile uint32_t *dwc,bool (*delay)(unsigned))
        :r(registry),g(r.gr0),a(r.gr1),c(r.freePages[3]),verify(held),
         instance(r.instance),id(owner),gen(epoch),h(handoff),
         port(r,id,gen,verify,dwc,delay),bank(port,g,a,c){}
    SetupSession243(const SetupSession243&)=delete;
    bool open(Transfer::Descriptor &native,Transfer::Addresses &out){
        out={};
#ifdef HES_USB_BULK
        if(r.mask<BulkPages::last)return false;
#endif
        if(attempted || !authorized() || !c || r.freePages[3]!=c ||
           Gate::missing(r,c) || r.ufs.active==id || r.ufs.defaultDomain==id)return false;
        attempted=true;
        if(Gate::reserve(r,h,[&](){return authorized() && port.halted();})!=Gate::complete ||
           !authorized() || Gate::missing(r,c))return false;
        r.freePages[3]=nullptr;r.usbBank=3;reserved=true;
        Transfer::Addresses staged{};
        if(!dma.start(bank,native,staged) || !port.arm()){
            close();return false;
        }
        out=staged;ready=true;return true;
    }
    bool finish(Transfer::Descriptor &native,uint8_t (&packet)[8]){
        return ready && authorized() && dma.finish(bank,port.pending(),native,packet);
    }
    template<class Run> unsigned control(Run run
#ifdef HES_USB_DUAL_ROLE
            ,Stock243 *board=nullptr
#endif
            ){
        if(!ready || !authorized() || !port.halted())return 0;
        ready=false;
        return dma.control(bank,[&](auto *ring,auto &page,auto check){
            unsigned value=run(port,ring,page,check);
#ifdef HES_USB_DUAL_ROLE
            if(board)port.retire(*board,check);
#endif
            return value;
        });
    }
#ifdef HES_USB_BULK
    uint8_t *payload()const{return dma.payload();}
#endif
#ifdef HES_USB_DUAL_ROLE
    unsigned recovered()const{return port.recovery();}
#endif
    unsigned progress()const{return bank.step;}
    unsigned controlRead(bool again)const{return again?bank.second:bank.observed;}
    bool needsClose()const{return reserved;}
    unsigned closeResult()const{
        if(port.haltResult())return port.haltResult();
        if(bank.detachStep)return bank.detachStep;
        return closeStep;
    }
    bool close(){
        ready=false;
        if(!reserved)return !r.usbQuarantined;
        closeStep=0x20;
        if(!authorized() || r.usbBank!=3 || r.freePages[3])return false;
        closeStep=0x21;
        if(!stopped && !dma.stop(bank))return false;
        stopped=true;closeStep=0x22;
        if(!authorized() || !port.halted()){r.usbQuarantined=true;return false;}
        r.quiescent=true;r.usbBank=~0u;r.freePages[3]=c;reserved=false;
        // The shared inventory can also change as a desktop service
        // registers. Keep both fresh snapshots in one transition.
#ifdef HES_JOINT_USB
        JointTransition guard;
        if(jointCb || !diskIO.held()){closeStep=0x23;r.usbQuarantined=true;return false;}
#endif
        const auto result=Gate::reserve(r,h,[&](){return authorized();});
        if(result!=Gate::complete){
            closeStep=0x24+unsigned(result);r.usbQuarantined=true;return false;
        }
        closeStep=0;return true;
    }
};
}

#include "command163.h"
#ifdef HES_USB_BULK
#include "HesBulk.h"
#endif
#ifdef HES_USB_DUAL_ROLE
#include "HesTypeC.h"
#include "HesSetupReset.h"
extern "C" unsigned hes_typec_state();
extern "C" void hes_host_report();
extern "C" void hes_device_link(unsigned);
#endif
#ifdef HES_PANEL
extern "C" void hes_panel_usb_done();
#endif
namespace hesusb {
// Keep the first enumeration alive while the host decides whether to
// configure it. Neither a repeated SET_ADDRESS nor a reset extends the
// allowance. No diagnostic payload is exposed before SET_CONFIGURATION.
struct ControlDeadline243 {
    unsigned limit=40000;
    unsigned quiet=0;
    unsigned attachWait=0;
    bool addressed=false,configured=false;
    // HES daily builds expose a second alternate setting. A Mac can
    // enumerate it but defer SET_CONFIGURATION for a local approval.
    // Keep the same identity and SETUP buffer while the dialog is open.
    // The first completed SET_ADDRESS starts the one bounded wait.
    bool waitForHost=false;
    static constexpr unsigned authorizationMs=300000;
    void observe(unsigned elapsed,unsigned address,unsigned config){
        if(config && !configured){
            configured=true;
            limit=elapsed+2400000;
        }else if(address && !addressed && !configured){
            addressed=true;
            limit=elapsed+(waitForHost?authorizationMs:40000);
        }
    }
    bool approvalIdle(unsigned stage,const Control160 &ctrl,const Command163 &queue)const{
        return stage==0x41 && waitForHost && addressed && !configured &&
               ctrl.address && !ctrl.config && ctrl.pending==Control160::none &&
               queue.waitingSetup() && queue.firstOut;
    }
    bool canSleep(unsigned elapsed,unsigned stage)const{
        return configured || addressed || (stage==10 && elapsed>=32000);
    }
    // Once the single silent restart has run, a late cable used to find
    // the peripheral already stopped. Sleep only on an empty ring with
    // no TRB, or a verified, untouched SS SETUP waiting for its first host.
    // A reset before CONNECT_DONE can also leave this pristine queue in
    // stage 15. Repeated bus events cannot refill the attach allowance.
    unsigned attachMs(unsigned elapsed,unsigned tick,unsigned stage,bool rearmed,
                      bool connected,unsigned trb,const Command163 &queue,bool prearmed=false){
        constexpr unsigned allowance=300000;
        if(prearmed){
            if(stage!=10 || !rearmed || trb!=0xc23 || !queue.firstOut || !queue.waitingSetup())return 0;
        }else if(trb || queue.firstOut)return 0;
        if(elapsed<256 || elapsed>=limit || attachWait>=allowance || connected ||
           addressed || configured || queue.error!=Command163::ok ||
           !((stage==10 && rearmed) || stage==15))return 0;
        unsigned ms=128-(tick&127);
        if(ms>4)ms=4;
        if(ms>allowance-attachWait)ms=allowance-attachWait;
        attachWait+=ms;
        limit+=ms;
        return ms;
    }
    // R175u backs off an empty xHCI host. HES uses a polled peripheral.
    // Only an idle EP0 OUT left waiting for the *next* SETUP can
    // sleep longer. Charge every skipped tick against both the ownership
    // check and the original session limit. Never defer a control stage.
    unsigned pauseMs(unsigned elapsed,unsigned tick,bool connected,const Control160 &ctrl,
                     const Command163 &queue){
        const bool pendingHost=waitForHost && addressed && !configured && !ctrl.config;
        if((!pendingHost && (!configured || ctrl.config!=1)) || !connected || !ctrl.address ||
           ctrl.pending!=Control160::none || !queue.waitingSetup()){
            quiet=0;
            return 1;
        }
        if(quiet<512){++quiet;return 1;}
        const unsigned boundary=128-(tick&127);
        unsigned ms=boundary<4?boundary:4;
        if(elapsed>=limit)return 1;
        return limit-elapsed<ms?limit-elapsed:ms;
    }
};
// A DISCONNECT or a RESET that cannot retain the idle SS SETUP poisons the queue.
// A host can enumerate before the log reader starts. In that case not a
// single vendor report has completed yet. Require an actual queue reset
// and a successfully posted EP0 OUT before making a bounded new attempt.
inline bool interruptedSetup243(unsigned stage,unsigned event,unsigned delivered,
        unsigned retries,unsigned firstOut,Command163::Error error){
    return stage==14 && !delivered && retries<2 && firstOut && error==Command163::reset &&
           ((event&0xfff)==1u || (event&0xfff)==0x101u);
}
// Keep the same private DMA lease, but discard its contents only after
// acknowledged halt, device soft reset and a second ownership check.
template<class Port,class Current,class Reset>
unsigned restartStream243(unsigned stage,unsigned event,unsigned delivered,unsigned retries,
        Port &port,Current current,Reset reset,volatile uint32_t *ring,Trb162::Page &page,
        unsigned firstOut=0,Command163::Error error=Command163::ok,bool idleAddress=false,
        bool prearmed=false){
    // On the very first RUN only, allow one reconnect after a silent
    // timeout. A prearmed SS SETUP is still owned by the controller:
    // require its original address, size and flags until acknowledged halt.
    if(stage==10){
        if(event || delivered || retries || port.pending()!=0)return stage;
        if(prearmed){
            if(!firstOut || error!=Command163::ok || page.lo!=Trb162::bus+64 ||
               page.hi || page.size!=8 || __atomic_load_n(&page.ctrl,__ATOMIC_ACQUIRE)!=0xc23)return stage;
        }else if(page.ctrl || firstOut)return stage;
    }else if(stage==0x41){
        // Host assigned an address but never configured the device. Allow
        // one fresh enumeration on the same verified DMA lease. No bulk
        // endpoint, control data phase or event may be outstanding.
        if(!idleAddress || retries || delivered || !firstOut || error!=Command163::ok ||
           port.pending()!=0 || !(__atomic_load_n(&page.ctrl,__ATOMIC_ACQUIRE)&1u))return stage;
    }else if(!delivered){
        if(!interruptedSetup243(stage,event,delivered,retries,firstOut,error))return stage;
    }else if(stage!=14 || retries>=2 || ((event&0xfff)!=1u && (event&0xfff)!=0x101u))return stage;
    if(!current() || !port.halt() || !port.halted())return 0x71;
    if(!current() || !reset() || !current() || !port.halted())return 0x72;
    for(unsigned i=0;i<1024;++i)ring[i]=0;
    page.lo=0;page.hi=0;page.size=0;
    for(auto &b:page.bytes)b=0;
#ifdef HES_USB_BULK
    for(auto &t:page.bulk){t.lo=0;t.hi=0;t.size=0;t.ctrl=0;}
#endif
    __atomic_store_n(&page.ctrl,0u,__ATOMIC_RELEASE);
    if(!current() || !port.arm() || !current())return 0x73;
    return 0;
}

// Both EP0 directions share the setup TRB. Optional data endpoints have
// distinct descriptors and never change the sideband report buffer.
template<class Current> struct ControlPort243 {
    volatile uint32_t *d;
    SetupPort243 &port;
    Trb162::Page &transfer;
    Current current;
    Report154 &report;
    volatile uint32_t *cb;
    unsigned boot;
    unsigned delivered=0;
#ifdef HES_USB_DUAL_ROLE
    Stock243 *sessionBoard=nullptr;
    DeviceCable cable{};
#endif
#ifdef HES_JOINT_USB
    unsigned panicStart=~0u, logId=0, logPart=0, preparedSeq=~0u;
    bool pendingReported=false;
    char logLine[96]{};
#ifdef HES_TOUCH_GPI
    unsigned touchPath[7]{};
#ifdef HES_TOUCH_DIAG
    unsigned touchLive[7]{};
#ifdef HES_TOUCH_STABILITY
    unsigned touchStability[7]{};
#endif
#ifdef HES_TOUCH_QUIET_START
    unsigned touchQuiet[7]{};
#endif
#endif
#endif
#endif
    uint16_t vid=0x1209,pid=1;
#ifdef HES_USB_BULK
    uint8_t *payload=nullptr;
    static constexpr unsigned lastEndpoint=3;
#else
    static constexpr unsigned lastEndpoint=1;
#endif
    static void sync(){
#if defined(__aarch64__)
        __asm__ volatile("dsb sy" ::: "memory");
#else
        __atomic_thread_fence(__ATOMIC_SEQ_CST);
#endif
    }
    bool readCmd(unsigned ep,uint32_t &v){
        if(ep>lastEndpoint || !current())return false;
        sync();v=d[515+ep*4];sync();return true;
    }
    bool writeParam(unsigned ep,unsigned i,uint32_t v){
        if(ep>lastEndpoint || i>2 || !current())return false;
        d[514+ep*4-i]=v;sync();return true;
    }
    bool writeCmd(unsigned ep,uint32_t op){
        if(ep>lastEndpoint || !current() || (d[515+ep*4]&0x400))return false;
        sync();d[515+ep*4]=op;sync();return true;
    }
    void waitOneUs(){port.waitUs(1);}
    bool command(unsigned ep,unsigned op,unsigned p0,unsigned p1){
        if(!writeParam(ep,0,p0) || !writeParam(ep,1,p1) ||
           !writeParam(ep,2,0) || !writeCmd(ep,0x400|op))return false;
        for(unsigned i=0;i<100;i++){
            uint32_t v;
            if(!readCmd(ep,v) || v==~0u)return false;
            if(!(v&0x400))return (v&0xf00f)==(op&15);
            waitOneUs();
        }
        return false;
    }
    unsigned lastEvent=0,nextTick=0;
    bool idleAddress=false,idleSetup=false;
    unsigned run(volatile uint32_t *ring,Command163 &queue,bool rearmed=false){
        (void)rearmed;
        idleAddress=idleSetup=false;
        lastEvent=0;
        if(!port.halted() || !current() || d[456] || d[450] || (d[448]&0x3f8))return 1;
        // No more than one resource per control direction. Hold DCFG
        // at the speed selected after PHY reset until CONNECT_DONE.
#ifdef HES_USB_DUAL_ROLE
        struct ClearLink {~ClearLink(){hes_device_link(0);}} clearLink;
        unsigned speedCode=0,phase=0;
        const unsigned requested=d[448]&7;
        if(requested!=0 && requested!=5)return 2;
        const unsigned packet=requested?512:64;
        // prepare() may have declined a power-only generation. Even if
        // UCSI changed in the meantime, reselect the PHY before EP0.
        if((sessionBoard && sessionBoard->parked) || cable.changed(hes_typec_state()))return 0x63;
#else
        d[448]=d[448]&~7u;sync();
        if(d[448]&7)return 2;
        const unsigned packet=64;
#endif
        d[450]=7;sync();
        if(d[450]!=7 || !command(0,9,0,0))return 3;
        for(unsigned ep=0;ep<2;ep++){
            if(!command(ep,1,packet<<3,(ep<<25)|0x500))return 4+ep*2;
            if(!command(ep,2,1,0))return 5+ep*2;
        }
        if(!port.halted() || !current())return 8;
        d[456]=3;sync();
        if(d[456]!=3)return 9;
        EventRing events;
        Control160 ctrl;
#ifdef HES_USB_BULK
        BulkEngine<ControlPort243> bulk(*this,payload);
        ctrl.bulk.offered=bulk.capable();
        // Make every exit, including a raw disconnect before UCSI, pass
        // through the same bulk teardown while the CB3 lease is live.
        auto serve=[&]()->unsigned{
#endif
        if(!current() || d[456]!=3)return 9;
#if defined(HES_USB_DUAL_ROLE) && defined(HES_JOINT_USB)
        // Arm OUT before RUN_STOP on the SS path. CONNECT_DONE may already
        // have a reset and the host's SETUP behind it in the same batch.
        SetupReset enumeration;
        if(!enumeration.prepare(*this,queue,requested))return 0x20+queue.error;
        if(!current() || d[456]!=3 || !port.halted())return 9;
#endif
        d[449]=(d[449]&~((15u<<5)|(1u<<19)))|0x80000000u;sync();
#ifdef HES_USB_SSH
        struct CloseChannel {~CloseChannel(){hes_ssh_close();}} closeChannel;
#endif
        unsigned stage=10;
        bool connected=false;
#ifdef HES_JOINT_USB
        ControlDeadline243 deadline;
#ifdef HES_USB_DUAL_ROLE
        deadline.waitForHost=true;
#endif
        const auto &limit=deadline.limit;
#else
        unsigned limit=40000;
#endif
#if defined(HES_USB_BULK) && defined(HES_JOINT_USB)
        ConfigTime clock;
#endif
        for(unsigned elapsed=0;elapsed<limit;elapsed++){
#if defined(HES_USB_BULK) && defined(HES_JOINT_USB)
            if(deadline.configured){
                elapsed=clock.elapsed(elapsed,hes_bulk_now_ms());
                if(elapsed>=limit)break;
            }
#endif
            const unsigned tick=nextTick++;
#ifdef HES_USB_DUAL_ROLE
            // Leave at a batch boundary. The caller still has to halt
            // both EP0 directions, close the stream and retire CB3.
            if(!(tick&3)){
                if(cable.changed(hes_typec_state(),connected)){
                    // First withdraw the two .117 local session signals.
                    // The hardware can then deliver DISCONNECT while its
                    // queue, endpoint memory and clocks are all still live.
                    if(!current() || !sessionBoard || !sessionBoard->deviceSession(false))return 0x69;
#ifdef HES_USB_BULK
                    if(!bulk.shutdown())return 0x66;
#endif
                    if(!queue.shutdown(*this,events,ring,ctrl,connected))return 0x68;
                    return 0x63;
                }
            }
#endif
            auto n=port.pending();
            if(!n){
                if(!(tick&127) && !current())return 12;
#ifdef HES_USB_BULK
                if(!bulk.poll())return 0x65;
#endif
#ifdef HES_JOINT_USB
#ifdef HES_DAILY_ROUTES
                if(!connected){
                    bool prearmed=false;
#ifdef HES_USB_DUAL_ROLE
                    // Don't defer fallback on a known cable whose host never
                    // answered. A late attach still gets the original budget.
                    prearmed=requested && stage==10 && rearmed && !cable.bound &&
                             queue.retainedSetup(transfer,false);
#endif
                    const unsigned ms=deadline.attachMs(elapsed,tick,stage,rearmed,
                                                        connected,transfer.ctrl,queue,prearmed);
                    if(ms){
                        elapsed+=ms-1;
                        nextTick+=ms-1;
                        IOSleep(ms);
                        continue;
                    }
                }
#endif
                if(deadline.canSleep(elapsed,stage)){
                    unsigned ms=1;
#ifdef HES_DAILY_ROUTES
                    ms=deadline.pauseMs(elapsed,tick,connected,ctrl,queue);
#ifdef HES_USB_BULK
                    if(bulk.selected()){bulk.pause();continue;}
#endif
                    elapsed+=ms-1;
                    nextTick+=ms-1;
#endif
                    IOSleep(ms);
                    continue;
                }
#endif
                if(!port.waitUs(50))return 11;
                continue;
            }
            if(!current())return 12;
#if defined(HES_JOINT_USB) && defined(HES_DAILY_ROUTES)
            deadline.quiet=0;
#endif
            auto start=events.position()/4;
            EventRing::Batch batch{};
            if(events.poll(ring,n,batch,[](unsigned){return true;})!=EventRing::consumed)return 13;
            for(unsigned i=0;i<batch.words;i++){
                unsigned w=ring[(start+i)%1024];lastEvent=w;
                if(w&1){
                    unsigned kind=(w>>8)&15;
                    if(kind<2){
#if defined(HES_USB_DUAL_ROLE) && defined(HES_JOINT_USB)
                        const bool retained=kind==1 && (!connected || ctrl.super()) &&
                            !cable.changed(hes_typec_state(),connected) &&
                            enumeration.retain(*this,queue,ctrl,w,deadline.configured,
                                               ring,start+i+1,batch.words-i-1);
                        if(requested && queue.firstOut){
                            char resetNote[94];
                            snprintf(resetNote,sizeof resetNote,
                                "MARK DAILY USBRESET %u %u %u %u %u %u %u %u",
                                kind,phase,queue.controlPhase(),unsigned(transfer.ctrl&1),
                                ctrl.lastStandard,unsigned(retained),enumeration.count(),stage);
                            hes_record(resetNote);
                        }
                        if(!retained && !queue.cancel())return 14;
#else
                        if(!queue.cancel())return 14;
#endif
#ifdef HES_USB_SSH
                        hes_ssh_close();
#endif
                        ctrl.reset();connected=false;stage=15;
#ifdef HES_USB_DUAL_ROLE
                        speedCode=phase=0;
                        hes_device_link(0);
#endif
                    }else if(kind==2){
#ifdef HES_USB_DUAL_ROLE
                        const unsigned speed=d[451]&7;
                        if(connected || !ctrl.negotiate(speed) || (ctrl.super() && !requested))return 16;
                        // A Gen2-capable peripheral can negotiate USB2 with
                        // the same connector. Update both existing resources
                        // before the first SETUP, without allocating new TRBs.
                        if(requested){
                            unsigned maxPacket=ctrl.super()?512:64;
                            for(unsigned ep=0;ep<2;++ep)
                                if(!command(ep,1,(2u<<30)|(maxPacket<<3),(ep<<25)|0x500))return 0x64;
                        }
                        char note[64];
                        snprintf(note,sizeof note,"MARK DAILY USBSPEED %u %u",requested,speed);
                        hes_record(note);
                        speedCode=speed+1;
                        phase=1;
                        hes_device_link(speedCode|(phase<<8));
                        hes_host_report();
#else
                        if(connected || (d[451]&7)>1)return 16;
#endif
#if defined(HES_USB_DUAL_ROLE) && defined(HES_JOINT_USB)
                        if(!enumeration.connect(*this,queue))return 0x20+queue.error;
#else
                        if(!queue.connect(*this))return 0x20+queue.error;
#endif
                        connected=true;stage=17;
#if defined(HES_JOINT_USB) && defined(HES_DAILY_ROUTES) && defined(HES_SYSTEM_ROOT)
                        if(deadline.attachWait>=1000)hes_record("MARK USB LATE ATTACH");
#endif
                    }
                    continue;
                }
#ifdef HES_USB_BULK
                if(((w>>1)&31)>1){
                    if(!connected || !bulk.event(w))return 0x66;
                    continue;
                }
#endif
                bool done=false;
                // Snapshot before SETUP consumption. Only the fixed vendor IN
                // request can copy this record into an outgoing data TRB.
                if(ctrl.config && (w&0x13ff)==0x40
#ifdef HES_JOINT_USB
                    // Both SETUP and status OUT can match. Reuse the fragment until EP0 acknowledges it.
                    && preparedSeq!=delivered
#endif
                ){
#ifdef HES_JOINT_USB
                    preparedSeq=delivered;
#endif
                    sync();
                    uint32_t live[10]={0xe6000243u,delivered,tick,boot,cb[0],cb[22],
                        d[451],queue.firstOut,queue.lastCommand,(ctrl.address<<8)|ctrl.config};
#ifdef HES_JOINT_USB
                    live[0]=0xda000243;
                    live[9]|=__atomic_load_n(&hes_gui_events,__ATOMIC_RELAXED)<<16;
#ifdef HES_DESKTOP
                    if(__atomic_load_n(&hes_gpu_clients,__ATOMIC_RELAXED))live[9]|=1u<<30;
#endif
                    live[3]=__atomic_load_n(&hes_pid1_seq,__ATOMIC_RELAXED);
                    live[4]=__atomic_load_n(&storageReads,__ATOMIC_RELAXED);
                    live[5]=__atomic_load_n(&storageLast,__ATOMIC_RELAXED);
                    live[6]=__atomic_load_n(&storageFail,__ATOMIC_RELAXED);
                    live[7]=(__atomic_load_n(&hes_pid1_code,__ATOMIC_RELAXED)<<16) |
                        (__atomic_load_n(&hes_pid1_fcntl,__ATOMIC_RELAXED)&65535);
                    live[8]=cb[22];
                    bool panicking=__atomic_load_n(&hes_message_ready,__ATOMIC_ACQUIRE);
                    if(panicking && panicStart==~0u)panicStart=delivered;
                    // Send a complete panic first, then alternate repeats with queued exit details.
                    unsigned phase=(delivered-panicStart)%34;
                    if(panicking && phase<17){

                        unsigned part=(delivered-panicStart)%17;
                        live[0]=0xdb000243;
                        live[3]=part;
                        for(unsigned j=0;j<6;j++){
                            unsigned word=0;
                            for(unsigned k=0;k<4;k++){
                                unsigned off=part*24+j*4+k;
                                word=(word<<8)|(off<391?(unsigned char)hes_first_message[off]:0);
                            }
                            live[4+j]=word;
                        }
#ifdef HES_SYSTEM_ROOT
#ifdef HES_DESKTOP
#ifdef HES_DAILY_ROUTES
                    }else if(!panicking && (delivered&127)==118){
                        live[0]=0xd3000243;
                        hes_health_snapshot(live+3,delivered>>7);
                    }else if(!panicking && (delivered&127)==119){
                        // A single fixed snapshot replaces a DD opportunity.
                        // Do not consume a text fragment or disturb the panic slots.
                        live[0]=0xd4000243;
                        hes_launch_snapshot(live+3);
#endif
                    }else if(!panicking && (delivered&127)==12){
                        // F9 is independent of the droppable text queues.
                        live[0]=0xf9000243;
                        for(unsigned j=0;j<7;j++)
                            live[3+j]=__atomic_load_n(hes_ws_activity+j,__ATOMIC_RELAXED);
#ifdef HES_DPU
                    }else if(!panicking && (delivered&127)==14){
                        // FE follows F9 and the optional FD. No queue, lock or MMIO.
                        live[0]=0xfe000243;
                        for(unsigned j=0;j<7;j++)
                            live[3+j]=__atomic_load_n(hes_dpu_counts+j,__ATOMIC_RELAXED);
                    }else if(!panicking && (delivered&127)==15){
                        // Keep the normal DA packet on excessive sampling delay.
                        if(hes_clock_sample(live+3))live[0]=0xff000243;
#endif
#ifdef HES_STORE_PROBE
                    }else if(!panicking && (delivered&127)==13 &&
                             (__atomic_load_n(&hes_ws_bsd[0],__ATOMIC_RELAXED) ||
                              __atomic_load_n(&hes_ws_count,__ATOMIC_RELAXED) ||
                              __atomic_load_n(&hes_watchdog_exits[0],__ATOMIC_RELAXED) ||
                              __atomic_load_n(&hes_watchdog_exits[1],__ATOMIC_RELAXED))){
                        // Immediately after F9. These are independent cumulative counters,
                        // sampled without taking the process lock or draining EXIT text.
                        live[0]=0xfd000243;
                        for(unsigned j=0;j<4;j++)
                            live[3+j]=__atomic_load_n(&hes_ws_bsd[j],__ATOMIC_RELAXED);
                        live[7]=__atomic_load_n(&hes_ws_count,__ATOMIC_RELAXED);
                        live[8]=__atomic_load_n(&hes_watchdog_exits[0],__ATOMIC_RELAXED);
                        live[9]=__atomic_load_n(&hes_watchdog_exits[1],__ATOMIC_RELAXED);
                    }else if(!panicking && (delivered&127)==88 &&
                             __atomic_load_n(&hes_dock_snapshot[0],__ATOMIC_RELAXED)){
                        live[0]=0xe9000243;
                        for(unsigned j=0;j<7;j++)
                            live[3+j]=__atomic_load_n(&hes_dock_snapshot[j],__ATOMIC_RELAXED);
                    }else if(!panicking && (delivered&63)==24){
                        live[0]=0xe5000243;
                        for(unsigned j=0;j<6;j++)
                            live[3+j]=__atomic_load_n(&hes_persona_snapshot[j],__ATOMIC_RELAXED);
                        live[9]=__atomic_load_n(&hes_drops,__ATOMIC_RELAXED);
#endif
                    }else if(!panicking && (delivered&31)==16){
                        live[0]=0xe4000243;
                        live[3]=__atomic_load_n(&armcpu_smp_running,__ATOMIC_RELAXED);
                        live[4]=(__atomic_load_n(&hes_store_check,__ATOMIC_ACQUIRE)<<16) |
                            __atomic_load_n(&native_data_persist_state,__ATOMIC_RELAXED);
                        live[5]=unsigned(__atomic_load_n(&native_data_persist_writes,__ATOMIC_RELAXED));
                        live[6]=unsigned(__atomic_load_n(&native_data_persist_syncs,__ATOMIC_RELAXED));
                        live[7]=unsigned(__atomic_load_n(&native_data_persist_errors,__ATOMIC_RELAXED));
                        live[8]=__atomic_load_n(&hes_gpu_clients,__ATOMIC_RELAXED);
                        live[9]=__atomic_load_n(&hes_gpu_busy_pct,__ATOMIC_RELAXED);
#endif
#ifdef HES_UFS_MCQ
#ifdef HES_QUIET_BOOT
#ifdef HES_UFS_WIDE
                    }else if(!panicking && (delivered&127)==4 &&
                             (__atomic_load_n(&hes_preempt_first[6],__ATOMIC_ACQUIRE) ||
                              __atomic_load_n(&hes_preempt_first[0],__ATOMIC_ACQUIRE))){
                        // Prefer the upper band once published. Each band
                        // is immutable. Do not consume a slot on quiet boots.
                        unsigned offset=__atomic_load_n(&hes_preempt_first[6],__ATOMIC_ACQUIRE)?6:0;
                        live[0]=0xf8000243;
                        live[3]=__atomic_load_n(&hes_preempt_slow,__ATOMIC_RELAXED);
                        for(unsigned j=0;j<6;j++)live[4+j]=__atomic_load_n(hes_preempt_first+offset+j,__ATOMIC_RELAXED);
#ifdef HES_UFS_S1
                    }else if(!panicking && (delivered&127)==28){
                        live[0]=0xf7000243;
                        for(unsigned j=0;j<7;j++)live[3+j]=__atomic_load_n(hesUfsViews+j,__ATOMIC_RELAXED);
#endif
                    }else if(!panicking && (delivered&127)==44){
                        live[0]=0xf6000243;
                        live[3]=__atomic_load_n(&hes_irq_slow,__ATOMIC_ACQUIRE);
                        uint64_t peak=__atomic_load_n(&hes_irq_peak,__ATOMIC_RELAXED);
                        live[4]=unsigned(peak>>32);
                        live[5]=unsigned(peak);
                        uint64_t hz;
                        __asm__ volatile("mrs %0, cntfrq_el0":"=r"(hz));
                        for(unsigned j=0;j<4;j++){
                            auto cost=__atomic_load_n(hesUfsDomain.cost+j,__ATOMIC_RELAXED);
                            live[6+j]=hz?unsigned(cost*1000/hz):~0u;
                        }
#ifdef HES_S1_DIAG
                    }else if(!panicking && (delivered&127)==0){
                        uint64_t hz;
                        __asm__ volatile("mrs %0, cntfrq_el0":"=r"(hz));
                        uint32_t sample[7];
                        if(hz<=UINT32_MAX && hesUfsDomain.diagSnapshot(sample,unsigned(hz))){
                            live[0]=0xe0000243;
                            for(unsigned j=0;j<7;j++)live[3+j]=sample[j];
                        }
#ifdef HES_S1_PAIR_RELEASE
                    }else if(!panicking && (delivered&127)==3){
                        live[0]=0xd8000243;
                        for(unsigned j=0;j<7;j++)
                            live[3+j]=__atomic_load_n(hesUfsDomain.revokes+j,__ATOMIC_RELAXED);
#endif
#endif
                    }else if(!panicking && (delivered&127)==60){
                        live[0]=0xf5000243;
                        for(unsigned j=0;j<7;j++)live[3+j]=__atomic_load_n(hesClientKinds+j,__ATOMIC_RELAXED);
                    }else if(!panicking && (delivered&127)==92){
                        live[0]=0xf4000243;
                        for(unsigned j=0;j<7;j++)
                            live[3+j]=__atomic_load_n(hesUfsDomain.s1.stats+j,__ATOMIC_ACQUIRE);
                    }else if(!panicking && (delivered&127)==124){
                        live[0]=0xf3000243;
                        for(unsigned j=0;j<7;j++)
                            live[3+j]=__atomic_load_n(hesRscStats+j,__ATOMIC_ACQUIRE);
                    }else if(!panicking && (delivered&127)==116){
                        live[0]=0xf2000243;
                        for(unsigned j=0;j<7;j++)
                            live[3+j]=__atomic_load_n(canoeIO.latency.stats+j,__ATOMIC_RELAXED);
#ifdef HES_CQ_WAIT
                    }else if(!panicking && (delivered&127)==117){
                        if(canoeIO.latency.snapshot(live+3))live[0]=0xe1000243;
#endif
                    }else if(!panicking && (delivered&127)==52){
                        live[0]=0xfc000243;
                        for(unsigned j=0;j<7;j++)
                            live[3+j]=__atomic_load_n(hes_present_counts+j,__ATOMIC_RELAXED);
                    }else if(!panicking && (delivered&127)==36){
                        live[0]=0xfb000243;
                        // High bytes: FB v1 marker and Goodix stage. The low
                        // 16 bits retain the same GUI flags as the DA packet.
                        live[3]=0xa1000000u|(__atomic_load_n(&hes_gui_events,__ATOMIC_ACQUIRE)&0xffffu);
#ifdef HES_TOUCH_GPI
                        live[3]|=(__atomic_load_n(&hes_touch_stage,__ATOMIC_RELAXED)&0xffu)<<16;
#endif
                        live[4]=__atomic_load_n(&hes_diag_contacts,__ATOMIC_RELAXED);
                        for(unsigned j=0;j<5;j++)
                            live[5+j]=__atomic_load_n(hes_diag_touch+j,__ATOMIC_RELAXED);
#ifdef HES_TOUCH_GPI
                        // Snapshot alongside FB, even if the host pauses before DF.
                        // Each word is independent, just as in FB.
                        for(unsigned j=0;j<7;j++)
                            touchPath[j]=__atomic_load_n(hes_touch_path+j,__ATOMIC_RELAXED);
#ifdef HES_TOUCH_DIAG
                        for(unsigned j=0;j<7;j++)
                            touchLive[j]=__atomic_load_n(hes_touch_live+j,__ATOMIC_RELAXED);
#ifdef HES_TOUCH_STABILITY
                        for(unsigned j=0;j<7;j++)
                            touchStability[j]=__atomic_load_n(hes_touch_stability+j,__ATOMIC_RELAXED);
#endif
#ifdef HES_TOUCH_QUIET_START
                        for(unsigned j=0;j<7;j++)
                            touchQuiet[j]=__atomic_load_n(hes_touch_quiet+j,__ATOMIC_RELAXED);
#endif
#endif
                    }else if(!panicking && (delivered&127)==37){
                        live[0]=0xdf000243;
                        for(unsigned j=0;j<7;j++)live[3+j]=touchPath[j];
#ifdef HES_TOUCH_DIAG
                    }else if(!panicking && (delivered&127)==38){
                        live[0]=0xdc000243;
                        for(unsigned j=0;j<7;j++)live[3+j]=touchLive[j];
#ifdef HES_TOUCH_STABILITY
                    }else if(!panicking && (delivered&127)==39){
                        live[0]=0xd6000243;
                        for(unsigned j=0;j<7;j++)live[3+j]=touchStability[j];
#endif
#ifdef HES_TOUCH_QUIET_START
                    }else if(!panicking && (delivered&127)==41){
                        live[0]=0xd5000243;
                        for(unsigned j=0;j<7;j++)live[3+j]=touchQuiet[j];
#endif
#ifdef HES_HID_QUEUE_DIAG
                    }else if(!panicking && (delivered&127)==43){
                        // Independent one-second worker. A racing write keeps DA intact.
                        if(hes_hid_queue_snapshot(live+3))live[0]=0xd7000243;
#endif
#endif
#endif
                    }else if(!panicking && (delivered&127)==20){
                        // Keep the normal DA packet if a publication overlaps this read.
                        unsigned seq=__atomic_load_n(&hesPerf.primeSeq,__ATOMIC_ACQUIRE);
                        unsigned snapshot[7];
                        for(unsigned j=0;j<7;j++)
                            snapshot[j]=__atomic_load_n(hesPerf.primeLog+j,__ATOMIC_RELAXED);
                        __atomic_thread_fence(__ATOMIC_ACQUIRE);
                        if(!(seq&1) && seq==__atomic_load_n(&hesPerf.primeSeq,__ATOMIC_RELAXED)){
                            live[0]=0xfa000243;
                            for(unsigned j=0;j<7;j++)live[3+j]=snapshot[j];
                        }
                    }else if(!panicking && (delivered&127)==100){
                        live[0]=0xf1000243;
                        for(unsigned j=0;j<7;j++)
                            live[3+j]=__atomic_load_n(hesPerf.stats+j,__ATOMIC_ACQUIRE);
                    }else if(!panicking && (delivered&127)==84){
                        live[0]=0xf0000243;
                        for(unsigned j=0;j<7;j++)
                            live[3+j]=__atomic_load_n(hesBcmPlan+j,__ATOMIC_ACQUIRE);
                    }else if(!panicking && (delivered&127)==68){
                        live[0]=0xef000243;
                        live[3]=__atomic_load_n(&hesScatterPages,__ATOMIC_RELAXED);
                        for(unsigned j=0;j<3;j++)
                            live[4+j]=__atomic_load_n(hesReadClasses+j,__ATOMIC_RELAXED);
                        for(unsigned j=0;j<3;j++)
                            live[7+j]=__atomic_load_n(dispatchIO.queueReport+j,__ATOMIC_RELAXED);
                    }else if(!panicking && (delivered&127)==76){
                        live[0]=0xee000243;
                        for(unsigned j=0;j<7;j++)
                            live[3+j]=__atomic_load_n(hesClientStats+j,__ATOMIC_RELAXED);
                    }else if(!panicking && (delivered&127)==108){
                        live[0]=0xed000243;
                        for(unsigned j=0;j<7;j++)
                            live[3+j]=__atomic_load_n(hesAheadStats+j,__ATOMIC_RELAXED);
                    }else if(!panicking && (delivered&127)==32){
                        live[0]=0xec000243;
                        unsigned info=__atomic_load_n(&canoeIO.depthInfo,__ATOMIC_ACQUIRE);
                        unsigned depth=info>>16,code=depth>16?17:depth;
                        live[3]=(info&65535)|((code&15)<<16)|((code&16)<<21)|
                            __atomic_load_n(&hesIts.report,__ATOMIC_ACQUIRE);
                        for(unsigned q=0;q<2;q++){
                            live[4+q]=__atomic_load_n(&dispatchIO.served[q],__ATOMIC_RELAXED);
                            live[6+q]=__atomic_load_n(&canoeIO.queueIrqs[q],__ATOMIC_RELAXED);
                            live[8+q]=__atomic_load_n(&dispatchIO.cores[q],__ATOMIC_RELAXED) |
                                (__atomic_load_n(hesIts.events+q,__ATOMIC_RELAXED)<<8);
                            // A failed redistributor enable cannot have ESI
                            // events. Reuse only the 21 event bits in lane 0.
                            // The report acquire above publishes the trace.
                            if(!q && ((live[3]>>20)&7)==5 && !(live[3]&(1u<<24)) &&
                               !(live[8]>>8) && hesIts.its.ctlTrace)
                                live[8]|=hesIts.its.ctlTrace<<8;
                            // Code 17 was impossible in the original EC packet.
                            // Preserve 21 bits per ESI counter at larger depths.
                            if(depth>16)live[8+q]=(live[8+q]&0x1fffffff)|
                                ((((depth-1)>>(3*q))&7u)<<29);
                        }
                    }else if(!panicking && (delivered&127)==96){
                        live[0]=0xeb000243;
                        live[3]=hesWideLimit()|__atomic_load_n(&dispatchIO.stats,__ATOMIC_RELAXED);
                        live[4]=__atomic_load_n(&dispatchIO.issued,__ATOMIC_RELAXED);
                        live[5]=__atomic_load_n(&dispatchIO.paired,__ATOMIC_RELAXED);
                        live[6]=__atomic_load_n(&dispatchIO.exhausted,__ATOMIC_RELAXED);
                        live[7]=__atomic_load_n(&hes_ws_submit_ok,__ATOMIC_RELAXED);
                        live[8]=__atomic_load_n(&hes_ws_submit_fail,__ATOMIC_RELAXED);
                        live[9]=__atomic_load_n(&hes_gui_events,__ATOMIC_RELAXED);
#endif
                    }else if(!panicking && (delivered&127)==64){
                        uint64_t hz;
                        __asm__ volatile("mrs %0, cntfrq_el0":"=r"(hz));
                        const uint64_t origin=__atomic_load_n(&hes_first_event[0],__ATOMIC_RELAXED);
                        live[0]=0xea000243;
                        live[3]=unsigned(hz);
                        for(unsigned i=1;i<5;i++){
                            const uint64_t value=__atomic_load_n(&hes_first_event[i],__ATOMIC_RELAXED);
                            live[3+i]=hz && origin && value>=origin ? unsigned((value-origin)*1000/hz):~0u;
                        }
                        live[8]=hz?unsigned(__atomic_load_n(&hesLockTicks,__ATOMIC_RELAXED)*1000/hz):~0u;
                        live[9]=hz?unsigned(__atomic_load_n(&hesCopyTicks,__ATOMIC_RELAXED)*1000/hz):~0u;
#endif
                    }else if(!panicking && (delivered&127)==120){
                        live[0]=0xe8000243;
                        for(unsigned j=0;j<7;j++)
                            live[3+j]=__atomic_load_n(canoeIO.report+j,__ATOMIC_RELAXED);
#endif
                    }else if(!panicking && (delivered&127)==56){
                        // Replace one ordinary DA sample. E2-E5 and panic keep their slots.
                        uint64_t route=__atomic_load_n(&hesRouteTicks,__ATOMIC_RELAXED);
                        uint64_t busy=__atomic_load_n(&hesBusyTicks,__ATOMIC_RELAXED);
                        live[0]=0xe7000243;
                        live[3]=unsigned(route>>32);live[4]=unsigned(route);
                        live[5]=unsigned(busy>>32);live[6]=unsigned(busy);
                        live[7]=__atomic_load_n(&hesTableReads,__ATOMIC_RELAXED);
                        live[8]=__atomic_load_n(&hesReadOps,__ATOMIC_RELAXED);
                        live[9]=__atomic_load_n(&storageReads,__ATOMIC_RELAXED);
                    }else if(!panicking && (delivered&31)==8){
                        // Preserve priority events and E2. One timing sample per 32 replies.
                        uint64_t hz;
                        __asm__ volatile("mrs %0, cntfrq_el0" : "=r"(hz));
                        uint64_t busy=__atomic_load_n(&hesBusyTicks,__ATOMIC_RELAXED);
                        live[0]=0xe3000243;
                        live[3]=unsigned(hz);
                        live[4]=unsigned(busy>>32);live[5]=unsigned(busy);
                        live[6]=__atomic_load_n(&hesWorstTicks,__ATOMIC_RELAXED);
                        live[7]=hesLinkGears;live[8]=hesLinkMode;
                        live[9]=__atomic_load_n(&hesReadOps,__ATOMIC_RELAXED);
                    }else if(!panicking && (delivered&31)==2){
                        live[0]=0xe2000243;
                        live[3]=__atomic_load_n(&hesReadOps,__ATOMIC_RELAXED);
                        live[4]=__atomic_load_n(&storageReads,__ATOMIC_RELAXED);
                        live[5]=__atomic_load_n(&hesDemandPages,__ATOMIC_RELAXED);
                        live[6]=__atomic_load_n(&hesCachePages,__ATOMIC_RELAXED);
                        live[7]=__atomic_load_n(&hesAheadPages,__ATOMIC_RELAXED);
                        live[8]=__atomic_load_n(&hesShortPolls,__ATOMIC_RELAXED);
                        live[9]=__atomic_load_n(&hesSleepPolls,__ATOMIC_RELAXED);
#endif
                    }else if((delivered&31)==1){
                        live[0]=0xde000243;
                        live[3]=native_owner_data_stage;live[4]=native_owner_data_status;
                        live[5]=native_gpu_addon_files;live[6]=native_gpu_addon_failed;
                        live[7]=native_owner_boot_shim_stage;live[8]=native_owner_boot_shim_status;
                        live[9]=__atomic_load_n(&hes_drops,__ATOMIC_RELAXED);
                    }else if(delivered&7){
                        if(!logId)logId=hes_take(logLine);
                        if(logId){
                            live[0]=0xdd000243;live[3]=(logId<<2)|logPart;
                            for(unsigned j=0;j<6;j++){
                                unsigned word=0;
                                for(unsigned k=0;k<4;k++)word=(word<<8)|(unsigned char)logLine[24*logPart+4*j+k];
                                live[4+j]=word;
                            }
                            if(++logPart==4){logId=0;logPart=0;}
                        }
                    }
#endif
                    report=Report154(live,243);
                }
                if(!connected || !queue.event(*this,w,ctrl,done,true)){
#ifdef HES_JOINT_USB
                    if(queue.error==Command163::descriptor)return 0x60+queue.descriptorFault();
#endif
                    return 0x30+queue.error;
                }
#ifdef HES_USB_BULK
                if(!bulk.update(ctrl))return 0x67;
#endif
#if defined(HES_JOINT_USB) && defined(HES_SYSTEM_ROOT)
                if(queue.superseded() && !pendingReported){
                    pendingReported=true;
                    hes_record("MARK USB SETUP_PENDING");
                }
#endif
                if(done){
                    ++delivered;
#ifdef HES_PANEL
                    hes_panel_usb_done();
#endif
#ifdef HES_JOINT_USB
                    // Count only completed status stages, never prepared fragments.
                    if(panicStart!=~0u && delivered-panicStart==17)
                        __atomic_store_n(&hes_panic_sent,1u,__ATOMIC_RELEASE);
#endif
                }
#ifdef HES_JOINT_USB
                deadline.observe(elapsed,ctrl.address,ctrl.config);
#ifdef HES_USB_BULK
                if(deadline.configured && !clock.armed)clock.elapsed(elapsed,hes_bulk_now_ms());
#endif
#ifdef HES_USB_DUAL_ROLE
                unsigned nextPhase=ctrl.config?3u:ctrl.address?2u:1u;
#ifdef HES_USB_BULK
                if(ctrl.config && bulk.selected())nextPhase=4;
#endif
                if(phase!=nextPhase){
                    phase=nextPhase;
                    hes_device_link(speedCode|(phase<<8));
                }
#endif
#else
                if(ctrl.config && limit==40000)limit=tick+80000;
#endif
                if(ctrl.pending==Control160::setAddress && !((w>>1)&31) && ((w>>6)&15)==1){
                    if(!current())return 18;
                    d[448]=(d[448]&~0x3f8u)|(ctrl.value<<3);sync();
                }
                stage=ctrl.config?(delivered?0x51:0x50):ctrl.address?0x41:0x40;
            }
            if(!port.consume(n))return 19;
        }
#if defined(HES_JOINT_USB) && defined(HES_USB_DUAL_ROLE)
        idleAddress=connected && !rearmed && deadline.approvalIdle(stage,ctrl,queue);
        idleSetup=requested && stage==10 && !rearmed && !connected && !lastEvent &&
                  !deadline.addressed && !deadline.configured && queue.retainedSetup(transfer,false);
#endif
        return stage;
#ifdef HES_USB_BULK
        };
        const unsigned result=serve();
        return bulk.shutdown()?result:0x66;
#endif
    }
};
}

#include "../ufs/occupancy179.h"
namespace hesusb {
// Single-owner board policy for the D243 RAM boot before nub publication.
// No registration for general XNU boots. The early platform thread owns
// the complete session and never exports any of its six pages.
template<class K> struct EarlyUsb243 {
    inline static hesufs::Registry registry{};
    inline static unsigned state=0,firstRead=0,lastRead=0,fsr=0,command=0,firstOut=0,lastEvent=0,reportCount=0,bootState=0;
    inline static uint8_t *buffers[2]{};
#ifdef HES_USB_BULK
    inline static bool extended=false;
#endif
    inline static hesufs::Occupancy179 occupancy{};
    static uintptr_t token(){return uintptr_t(&buffers);}
    static bool held(uintptr_t provider,uintptr_t domain,uint64_t epoch,unsigned slot,
                     unsigned sid,unsigned cb,unsigned asid){
        return __atomic_load_n(&state,__ATOMIC_ACQUIRE)==1 && provider==uintptr_t(&registry) &&
            domain==token() && epoch==1 && slot==3 && sid==64 && cb==3 && asid==3 &&
            !registry.usbQuarantined && ((registry.usbBank==3 && !registry.freePages[3]) ||
            (registry.usbBank==~0u && registry.freePages[3]));
    }
    static bool available(uintptr_t id,uint64_t pa){
        if(!held(registry.instance,id,1,3,64,3,3) || !buffers[0] || !buffers[1])return false;
        unsigned matches=0;
        for(unsigned i=0;i<6;i++){
            auto p=buffers[i>=4]+4096*(i%4);
            if(K::translate(p)==pa && K::translate(p+4095)==pa+4095)++matches;
        }
#ifdef HES_USB_BULK
        if(extended)for(unsigned i=0;i<BulkPages::count;i++){
            auto p=buffers[1]+4096*(BulkPages::first+i);
            if(K::translate(p)==pa && K::translate(p+4095)==pa+4095)++matches;
        }
#endif
        return matches==1;
    }
    struct Pages {
        static uint8_t *alloc(size_t n){
            if(!held(registry.instance,token(),1,3,64,3,3))return nullptr;
            if(n!=8192 && n!=16384
#ifdef HES_USB_BULK
               && n!=BulkPages::bytes
#endif
            )return nullptr;
            auto &buf=buffers[n!=16384];
            if(buf)return nullptr;
            buf=K::alloc(n);
#ifdef HES_USB_BULK
            if(n!=16384)extended=buf && n==BulkPages::bytes;
#endif
            return buf;
        }
        static void release(uint8_t *p,size_t n){
            auto &buf=buffers[n!=16384];
            if(buf==p){buf=nullptr;K::release(p,n);}
        }
        static uint64_t translate(uint8_t *p){return K::translate(p);}
    };
    template<class Check,class Prepare,class Barrier>
    static __attribute__((noinline)) unsigned run(volatile uint32_t *g,volatile uint32_t *a,
        volatile uint32_t *c,volatile uint32_t *d,hesufs::Usb152::Handoff h,
        Check exclusive,Prepare prepare,Barrier sync,bool (*delay)(unsigned)
#ifdef HES_USB_DUAL_ROLE
        ,Stock243 *board=nullptr
#endif
        ){
        if(!g || !a || !c || !d || !exclusive() || !(g[8]&(1u<<14)))return 0xe6010000;
        unsigned old=0;
        if(!__atomic_compare_exchange_n(&state,&old,1u,false,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE))
            return 0xe6020000;
#ifdef HES_USB_DUAL_ROLE
        // On replug GPI, WLAN and ADSP are live. Compare the current
        // pinned inventory under the shared transition lock. The initial
        // two-route snapshot is no longer the correct baseline.
        {
            JointTransition lock;
            if(jointCb || !diskIO.held())return 0xe6030040;
        }
#else
        for(unsigned n=0;n<3;n++){
            sync();
            if(!occupancy.sample([&](unsigned off){return g[off/4];}) ||
               occupancy.counts!=0x202 || occupancy.banks[0]!=5 ||
               occupancy.banks[1] || occupancy.banks[2])return 0xe6030000|occupancy.failure;
        }
#endif
        auto &r=registry;
        r.gr0=g;r.gr1=a;r.instance=uintptr_t(&r);
        r.usb={r.instance,0,0,64,1,1,1,true,false,false,false,false,false};
        r.ufs.sid=0x60;
        r.mask=0xffffffff;r.pageAvailable=available;
        unsigned prep=prepare();
        if(prep)return prep;
        if(!exclusive() || (d[449]&0xc0000000) || !(d[451]&(1u<<22)) ||
           d[450] || d[456] || d[256] || d[257] || !Preflight172::disabledSize(d[258]) || d[259])return 0xe6040000;
        r.exclusive=true;r.coherent=true;r.quiescent=true;r.freePages[3]=c;
        SetupSession243<Pages> session(r,token(),1,held,h,d,delay);
        XdciSetup243::Descriptor desc{XdciSetup243::io.setup,8,0xc23};
        XdciSetup243::Addresses addresses{};
        unsigned result=0xe6050000;
        if(session.open(desc,addresses)){
            r.quiescent=false;
            uint32_t words[10]={0x243,0xe6};
            Report154 report(words,243);
            unsigned value=session.control([&](auto &port,auto *ring,auto &page,auto check){
                ControlPort243<decltype(check)> bus{d,port,page,check,report,c,bootState};
#ifdef HES_USB_DUAL_ROLE
                bus.sessionBoard=board;
#endif
#ifdef HES_USB_BULK
                bus.payload=session.payload();
#endif
                for(unsigned retries=0;;++retries){
#ifdef HES_JOINT_USB
                    Command163 queue{true};
                    const unsigned before=bus.delivered;
#else
                    (void)retries;
                    Command163 queue{};
#endif
                    unsigned stage=bus.run(ring,queue,retries!=0);
                    reportCount=bus.delivered;command=queue.lastCommand;firstOut=queue.firstOut;lastEvent=bus.lastEvent;
#ifdef HES_JOINT_USB
                    const unsigned completed=bus.delivered-before;
                    const bool early=interruptedSetup243(stage,lastEvent,completed,retries,
                                                        queue.firstOut,queue.error);
                    if(!early && !bus.idleAddress && stage!=10 && (stage!=14 || !completed))return stage;
#ifdef HES_USB_DUAL_ROLE
                    // A raw DWC3 disconnect can win the race against UCSI.
                    // Withdraw the session before halt, even on the retry
                    // path. Keep the original DMA lease until close.
                    if(bus.cable.changed(hes_typec_state()))return 0x63u;
                    if(!board || !check() || !board->deviceSession(false))return 0x69u;
                    bool changed=false;
#endif
                    unsigned stop=restartStream243(stage,lastEvent,completed,retries,port,check,
                        [&](){
                            IOSleep(100);
                            if(!exclusive() || !check() || !port.halted())return false;
#ifdef HES_USB_DUAL_ROLE
                            // Do not reset an old receiver for a new cable.
                            // Finish teardown and retrain via the role worker.
                            changed=bus.cable.changed(hes_typec_state()) ||
                                (board->ss && board->comboOwned && !board->laneReady());
                            if(changed)return false;
#endif
                            return prepare(true)==0;
                        },ring,page,queue.firstOut,queue.error,bus.idleAddress,bus.idleSetup);
#ifdef HES_USB_DUAL_ROLE
                    if(changed)return 0x63u;
#endif
                    if(stop)return stop;
                    // Keep the staged report and its sequence until status OUT.
                    // A fresh queue starts with a new SETUP on the reset ring.
#ifdef HES_SYSTEM_ROOT
                    if(early)hes_record((lastEvent&0x100)?"MARK USB FIRST RESET":"MARK USB FIRST DISCONNECT");
                    else if(stage==10)hes_record("MARK USB REARM SILENT");
                    else if(stage==0x41)hes_record("MARK USB REARM ADDRESS");
                    else hes_record((lastEvent&0x100)?"MARK USB REARM RESET":"MARK USB REARM DISCONNECT");
#endif
#else
                    return stage;
#endif
                }
            }
#ifdef HES_USB_DUAL_ROLE
            ,board
#endif
            );
#ifdef HES_USB_DUAL_ROLE
            if(session.recovered()){
                char note[80];
                snprintf(note,sizeof note,"MARK DAILY USBHALT %u %u %u",value,
                         session.recovered()-1,session.closeResult());
                hes_record(note);
            }
#endif
            result=0xe6060000|(value<<8)|((d[451]>>18)&0xf);
            r.quiescent=portStopped(d);
        }else result|=session.progress()<<8;
        firstRead=session.controlRead(false);lastRead=session.controlRead(true);
        sync();fsr=c[22];sync();
        if(!session.close() || r.usbQuarantined || buffers[0] || buffers[1]){
            r.usbQuarantined=true;
            __atomic_store_n(&state,3u,__ATOMIC_RELEASE);
#ifdef HES_USB_DUAL_ROLE
            // Keep the exit cause (e.g. 63 for a new cable role) and
            // distinguish a held event, endpoint and DMA release failure.
            if((result>>16)==0xe606u)
                return 0xe6100000u|(result&0xff00u)|session.closeResult();
#endif
            return result|0x80;
        }
        r.freePages[3]=nullptr;r.exclusive=false;
        __atomic_store_n(&state,2u,__ATOMIC_RELEASE);
        return result;
    }
    static bool portStopped(volatile uint32_t *d){return !(d[449]&0xc0000000) && (d[451]&(1u<<22));}
};
}
