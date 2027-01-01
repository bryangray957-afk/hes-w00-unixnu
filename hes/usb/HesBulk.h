// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include "HesBulkPages.h"
#include "trb162.h"
namespace hesusb {
// Control setup has its own bounded microsecond poll count. Once the
// configuration is live neither USB events nor short sleeps are clocks.
struct ConfigTime {
    uint64_t started=0;
    unsigned base=0;
    bool armed=false;
    unsigned elapsed(unsigned tick,uint64_t now){
        if(!armed){started=now;base=tick;armed=true;}
        const uint64_t delta=now-started;
        return delta>~0u-base?~0u:base+unsigned(delta);
    }
};
// USB31 endpoint pair. Only the Type-C worker writes MMIO. A blocked
// devfs caller owns no MMIO, wired pointer or stream lease.
template<class IO> class BulkEngine {
    IO &io;
    uint8_t *payload;
    struct Direction {unsigned resource=0,token=0;} active[2]{};
    unsigned revision=0,stalls=0,checks=0;
    bool allocated=false,enabled=false,online=false;
    unsigned drain=0,ending=0;
    static constexpr unsigned flags=0xc12; // NORMAL | LST | IOC | ISP
    static constexpr unsigned buffer(unsigned i){return BulkPages::bus+i*HES_BULK_BLOCK;}
    static constexpr unsigned trb(unsigned i){
        return Trb162::bus+__builtin_offsetof(Trb162::Page,bulk)+i*64;
    }
    void offline(){
        if(online)hes_bulk_online(0);
        online=false;
    }
    bool mask(unsigned next){
        if(!io.current() || io.d[456]!=(enabled?15u:3u))return false;
        io.d[456]=next;io.sync();
        if(!io.current() || io.d[456]!=next)return false;
        enabled=next==15;
        return true;
    }
    bool end(unsigned i){
        auto &a=active[i];
        if(!a.token)return true;
        unsigned ep=i+2,cmd;
        // USB31 requires the no-IOC delay, even if CMDACT clears early.
        // Do not release DMA or submit again until all prior events drain.
        const unsigned bit=1u<<i;
        if((ending&bit) || !a.resource || !io.readCmd(ep,cmd) || (cmd&0x400) ||
           !io.writeParam(ep,0,0) || !io.writeParam(ep,1,0) || !io.writeParam(ep,2,0))return false;
        ending|=bit; // no replay of an ambiguous ENDTRANSFER on scope exit
        if(!io.writeCmd(ep,0xc08|(a.resource<<16)) || !io.port.waitUs(1000) ||
           !io.readCmd(ep,cmd) || (cmd&0xf40f)!=8)return false;
        hes_bulk_finish(i,a.token,nullptr,0);
        a={};drain|=bit;ending&=~bit;
        return true;
    }
    bool start(unsigned i,unsigned token){
        if(!token || !enabled || stalls || !io.current())return false;
        const unsigned ep=i+2;
        uint32_t cmd;
        if(!io.readCmd(ep,cmd) || (cmd&0x400))return false;
        auto &t=io.transfer.bulk[i];
        t.lo=buffer(i);t.hi=0;t.size=HES_BULK_BLOCK;
        __atomic_store_n(&t.ctrl,flags|1,__ATOMIC_RELEASE);
        io.sync();
        if(!io.command(ep,6,0,trb(i)) || !io.readCmd(ep,cmd) ||
           (cmd&0xf40f)!=6 || !((cmd>>16)&127))return false;
        active[i]={(cmd>>16)&127,token};checks=0;
        return true;
    }
public:
    unsigned counts[2]{},shorts=0;
    BulkEngine(IO &port,uint8_t *p):io(port),payload(p){}
    BulkEngine(const BulkEngine&)=delete;
    ~BulkEngine(){offline();}
    bool capable()const{
        if(!payload || !io.current())return false;
        uint32_t caps=io.d[83]; // GHWPARAMS3
        unsigned total=(caps>>12)&63,in=(caps>>18)&31;
        return caps!=~0u && total<=32 && in>=2 && total>=in+2 && hes_bulk_register();
    }
    // A new alternate setting takes effect only after its EP0 status ACK.
    bool update(const Control160 &ctrl){
        const auto &c=ctrl.bulk;
        if(c.revision==revision)return true;
        revision=c.revision;
        if(!c.offered)return true;
        offline();
        if(!end(0) || !end(1))return false;
        const auto clear=[&](unsigned i){return io.command(2+i,i && ctrl.super()?0x805:5,0,0);};
        if(c.committed==BulkControl::halt || c.committed==BulkControl::resume){
            // CLEAR_FEATURE resets exactly one endpoint's data toggle,
            // even if it was already clear. Preserve the peer's sequence.
            if(!enabled || !c.alt || (c.mask!=1 && c.mask!=2))return false;
            unsigned i=c.mask-1;
            if(c.committed==BulkControl::resume){
                if(!clear(i))return false;
            }else if(!(stalls&c.mask) && !io.command(2+i,4,0,0))return false;
            stalls=c.halted;
        }else{
            if(enabled){
                for(unsigned i=0;i<2;i++)if((stalls&(1u<<i)) && !clear(i))return false;
                if(!mask(3))return false;
            }
            stalls=0;
            // A new SET_CONFIGURATION invalidates the resource allocation.
            // Defer DEPSTARTCFG(2) until a host selects alt 1. This leaves
            // EP0 resources 0/1 and diagnostics-only hosts undisturbed.
            if(c.committed==BulkControl::none)allocated=false;
            if(!c.alt)return true;
            if(!ctrl.config || !payload || !io.current())return false;
            if(!allocated && !io.command(0,0x20009,0,0))return false;
            const unsigned mps=BulkControl::packet(ctrl.speed);
            for(unsigned ep=2;ep<=3;ep++){
                unsigned p0=4|(mps<<3)|((ep&1)<<17);
                // Each SET_INTERFACE starts new endpoint sequences (also
                // alt 1 -> alt 1). Reuse the existing transfer resources.
                if(!io.command(ep,1,p0,(ep<<25)|0x100))return false;
                if(!allocated && !io.command(ep,2,1,0))return false;
            }
            allocated=true;
            if(!mask(15))return false;
        }
        if(!stalls){hes_bulk_online(1);online=true;}
        return true;
    }
    // Called only at an empty ring. A just-ended request may still have a
    // completion in this batch, but may never complete a later user call.
    bool poll(){
        if(!online)return true;
        // Recheck the ring after the no-IOC delay. A completion can arrive
        // between the caller's empty sample and acquiring the next token.
        if(drain){
            io.sync();
            if(!io.current())return false;
            if(io.port.pending())return true;
            drain=0;
        }
        bool ok=true;
        for(unsigned i=0;i<2;i++){
            auto &d=active[i];
            if(d.token && !hes_bulk_current(i,d.token) && !end(i))ok=false;
        }
        if(!ok || drain)return ok;
        for(unsigned i=0;i<2;i++){
            if(active[i].token)continue;
            unsigned token=hes_bulk_claim(i,payload+i*HES_BULK_BLOCK);
            if(token && !start(i,token))return false;
        }
        return true;
    }
    bool event(unsigned w){
        unsigned ep=(w>>1)&31;
        if((w&1) || ep<2 || ep>3 || ((w>>6)&15)!=1 || (w&0x1000))return false;
        unsigned i=ep-2;
        auto &d=active[i];
        if(!d.token)return (drain&(1u<<i))!=0;
        auto &t=io.transfer.bulk[i];
        if(!enabled || !online || !io.current() || __atomic_load_n(&t.ctrl,__ATOMIC_ACQUIRE)!=flags ||
           t.lo!=buffer(i) || t.hi)return false;
        io.sync();
        unsigned left=t.size;
        if(left>HES_BULK_BLOCK || (i && left))return false;
        if(!left)++counts[i];else ++shorts;
        hes_bulk_finish(i,d.token,payload+i*HES_BULK_BLOCK,!left);
        d={};
        return true;
    }
    // No new client may claim a buffer while the DP/host mux takes over.
    // End outstanding non-control resources before clearing DCTL.RUN_STOP.
    // The halt path still has to acknowledge their completion events.
    bool shutdown(){
        offline();
        const bool received=end(0);
        const bool sent=end(1);
        return received && sent;
    }
    bool selected()const{return online;}
    void pause(){
        // No sub-millisecond polling for idle or stalled endpoints.
        bool fast=(active[0].token || active[1].token) && checks<12;
        if(fast)++checks;
        hes_bulk_wait(fast);
    }
};
}
