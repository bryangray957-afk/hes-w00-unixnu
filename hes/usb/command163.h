#pragma once
#include "trb162.h"
#ifdef HES_USB_DUAL_ROLE
#include "event154.h"
#endif
namespace hesusb {
// One control pipe on an already configured device. The backend owns both
// EP0 directions and checks the lease on each ordered register access.
// Arguments to writeParam are logical PAR numbers, not byte offsets.
class Command163 {
    Trb162 trb;
    bool active=false,started=false;
    unsigned dir=0;
public:
    enum Error { ok, busy, ownership, descriptor, timeout, rejected, sequence, reset };
    Error error=ok;
    unsigned resource=0;
    uint32_t firstOut=0,lastCommand=0;
    Command163()=default;
    explicit Command163(bool stream):trb(stream){}
    unsigned superseded()const{return trb.superseded;}
    bool waitingSetup()const{
        return started && active && error==ok && !dir && trb.waitingSetup();
    }
    unsigned descriptorFault()const{return trb.fault==Trb162::clean?Trb162::badArm:trb.fault;}
    Command163(const Command163&)=delete;
private:
    bool fail(Error e){if(error==ok)error=e;return false;}
#ifdef HES_USB_DUAL_ROLE
    template<class IO> bool stallControl(IO &io){
        if(!io.writeParam(0,0,0) || !io.writeParam(0,1,0) ||
           !io.writeParam(0,2,0) || !io.writeCmd(0,0x404))return fail(ownership);
        for(unsigned i=0;i<100;i++){
            uint32_t v=0;
            if(!io.readCmd(0,v) || v==~0u)return fail(ownership);
            if(!(v&0x400))return (v&0xf00f)==4 || fail(rejected);
            io.waitOneUs();
        }
        return fail(timeout);
    }
#endif
    template<class IO> bool submit(IO &io,unsigned d){
        if(error!=ok || active)return fail(sequence);
        uint32_t cmd=0;
        if(!io.readCmd(d,cmd) || cmd==~0u)return fail(ownership);
        if(cmd&0x400)return fail(busy);
        if(!trb.arm(io.transfer,d))return fail(descriptor);
        if(!io.writeParam(d,0,0) || !io.writeParam(d,1,Trb162::bus) ||
           !io.writeParam(d,2,0) || !io.writeCmd(d,0x406))return fail(ownership);
        for(unsigned i=0;i<100;++i){
            if(!io.readCmd(d,cmd) || cmd==~0u)return fail(ownership);
            if(!(cmd&0x400)){
                lastCommand=cmd;
                if(!d && !firstOut)firstOut=cmd;
                // EP0 OUT owns resource zero on DWC3. Active state is
                // tracked separately, including the OUT status stage.
                if((cmd&0xf00f)!=6 || (d && !((cmd>>16)&127)))return fail(rejected);
                resource=(cmd>>16)&127;
                active=true;dir=d;
                return true;
            }
            io.waitOneUs();
        }
        return fail(timeout);
    }
public:
#ifdef HES_USB_DUAL_ROLE
    // .117 soft_disconnect waits HZ/2 for the current DATA/STATUS phase
    // after shutting down bulk. We poll instead of depending on gadget IRQs.
    // SETUP is the idle state, including an armed EP0 OUT resource zero.
    template<class IO> bool shutdown(IO &io,EventRing &events,
                                    const volatile uint32_t *ring,Control160 &ctrl,
                                    bool waitDisconnect=false){
        if(!started || (!waitDisconnect && trb.phase()==Ep161::setup))return true;
        // dwc3_otg_start_peripheral(false) gives the controller 99 x
        // 20 ms to report the natural disconnect before forced pulldown.
        // Service the event queue during that window, with the lease pinned.
        const unsigned grace=waitDisconnect?99u:0u;
        for(unsigned i=0;i<=grace+500;++i){
            if(!io.current())return false;
            const unsigned n=io.port.pending();
            if(n){
                const unsigned first=events.position()/4;
                EventRing::Batch batch{};
                if(events.poll(ring,n,batch,[](unsigned){return true;})!=EventRing::consumed)
                    return false;
                // A disconnect or bus reset already retired the transaction.
                // Do not submit a new status stage against the next host.
                if(batch.devices&3u)return io.port.consume(n);
                for(unsigned j=0;j<batch.words && trb.phase()!=Ep161::setup;++j){
                    const unsigned w=ring[(first+j)%1024];
                    if((w&1) || ((w>>1)&31)>1 || ((w>>6)&15)==7)continue;
                    bool done=false;
                    if(!event(io,w,ctrl,done,true))return false;
                    if(trb.phase()==Ep161::setup)break;
                }
                if(!io.port.consume(n))return false;
            }
            if(i>=grace && trb.phase()==Ep161::setup)return true;
            if(i<grace+500 && !io.port.waitUs(i<grace?20000u:1000u))return false;
        }
        // Match dwc3_ep0_end_control_data on timeout. End only a known
        // controller-owned TRB. Do not reuse DMA memory before DEVCTRLHLT.
        if(!io.current() || io.port.pending())return false;
        if(active && (__atomic_load_n(&io.transfer.ctrl,__ATOMIC_ACQUIRE)&1u)){
            if((dir && !resource) || !io.command(dir,0x108u|(resource<<16),0,0))return false;
            active=false;resource=0;
        }
        return stallControl(io);
    }
#endif
    // Unproven ownership, disconnect or an interrupted data/status stage
    // still requires a full halt and a new queue.
    bool cancel(){return !started || fail(reset);}
#ifdef HES_USB_DUAL_ROLE
    bool retainedSetup(const Trb162::Page &page,bool completed)const{
        return started && active && error==ok && !dir && firstOut &&
               trb.retainedSetup(page,completed);
    }
    unsigned controlPhase()const{return unsigned(trb.phase());}
#endif
    template<class IO> bool connect(IO &io){
        if(started)return fail(sequence);
        started=true;
        return submit(io,0);
    }
    template<class IO> bool event(IO &io,uint32_t w,Control160 &c,bool &done,bool repeat=false){
        if(!started || error!=ok || (w&1) || ((w>>1)&31)>1)return fail(sequence);
        unsigned d=(w>>1)&1,kind=(w>>6)&15;
        if(kind==3){
            unsigned stage=(w>>12)&3;
            if(stage==1 && active && d==dir &&
               (trb.phase()==Ep161::dataIn || trb.phase()==Ep161::dataOut))return true;
#ifdef HES_USB_DUAL_ROLE
            if(stage==2 && !active && d && trb.phase()==Ep161::statusAfterOut)return submit(io,1);
#endif
            if(stage!=2 || active || trb.phase()!=(d?Ep161::statusIn:Ep161::statusOut))
                return fail(sequence);
            return submit(io,d);
        }
        if(kind!=1 || !active || dir!=d)return fail(sequence);
        if(!trb.complete(w,c,done,io.vid,io.pid,&io.report))return fail(descriptor);
        active=false;resource=0;
        switch(trb.phase()){
#ifdef HES_USB_DUAL_ROLE
        case Ep161::dataOut:return submit(io,0);
        case Ep161::statusAfterOut:return true;
        case Ep161::stalled:
            if(!stallControl(io))return false;
            trb.restartSetup(c);
            return submit(io,0);
#endif
        case Ep161::dataIn:return submit(io,1);
        case Ep161::statusIn:
        case Ep161::statusOut:return true;
        case Ep161::setup:return (done && !repeat) || submit(io,0);
        default:return fail(sequence);
        }
    }
};
}
