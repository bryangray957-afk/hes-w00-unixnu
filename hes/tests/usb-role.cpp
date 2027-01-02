// SPDX-License-Identifier: BSD-2-Clause-Patent
// Run the actual port manager, controller, stream lease and page table code
// against simulated RAM, UCSI, MMIO and IOKit/XHCI callbacks.
#define HES_USB_ROLE_FIXTURE 1
#define HES_USB_DUAL_ROLE 1
#define HES_USB_BULK 1
#include "../usb/trial192.h"
#include "usb-qmp.cpp"
#include "usb-host-pages.cpp"
#include "../usb/HesTypeC.h"
#include "../ufs/usb152.h"
#include "../ufs/wired.h"
#include <cstring>
#define HES_JOINT_USB 1
struct JointTransition {
    static inline bool held=false;
    JointTransition(){assert(!held);held=true;}
    ~JointTransition(){assert(held);held=false;}
};
static volatile uint32_t *jointCb=nullptr,*jointMapped=nullptr;
static unsigned jointControl,jointLo,jointHi;
static hesufs::Inventory jointInventory;
static struct {hesufs::Inventory inv;} hesOccupancy;
static struct {
    bool held()const{return JointTransition::held && (!jointCb || jointCb==jointMapped);}
} diskIO;
static void IODelay(unsigned){Sim::step();}
#include "usb-bank.inc"
namespace hesusb {
template<class K> struct EarlyUsb243 {
    static inline hesufs::Registry registry{};
    static inline unsigned state=2,lastEvent=0;
    static inline void *buffers[2]{};
};
}
static unsigned state=0;
static unsigned hes_typec_state(){return state;}
static void IOSleep(unsigned);
static void hes_record(const char *msg){
    assert(!strncmp(msg,"MARK DAILY USBROLE ",19) ||
           !strncmp(msg,"MARK DAILY USBCORE ",19));
}
#include "../usb/HesDualRole.h"
using Manager=PortManager<Memory>;
using Dev=Manager::Device;
static constexpr unsigned device=unsigned(Role::Device)|8,host=unsigned(Role::Host)|16,
    detached=unsigned(Role::Detached)|24,again=unsigned(Role::Device)|32;
enum Path {OK,Busy,OtherMux,RepeatFail,Stopped,TornDown,FailedClose,FailedAttach,BadSync,AllocFail,RoleChange,Alien,LiveTimeout,NoEarlyReset,ResetOnExitStalls,FamilyReset,DriverFailure,DisplayFailure,IdReturns,IdMissing};
static Path path=OK;
static bool usingMux,usingRep,started;
static unsigned polls=0,stops=0,mode=0,updates=0,links=0;
static bool displayActive=false;
static unsigned loads,lookups,after,detachAt;
static bool mismatch;
static unsigned holdDock,nextPower,parkWait;
extern "C" {
static HesUsbStop terminal{};
void hes_usb_failed(const HesUsbStop *stop){terminal=*stop;}
unsigned hes_dp_link_stage(unsigned){return displayActive?4u:0u;}
void hes_typec_wait(unsigned expected){
    assert(expected==state && !JointTransition::held && !jointCb && !started &&
           !Manager::pages.published && Dev::state==2 && Sim::hw->board.parked);
    assert(++parkWait<6);
    if(state==detached){state=nextPower?66:again;return;}
    assert(state==66 && nextPower && !Sim::hw->board.ss);
    state=nextPower;nextPower=0;
    if(roleOf(state)==Role::Display)mode=0x283;
}
int hesUsbVmShift=14;
uint64_t hesUsbFirst=Memory::base,hesUsbBase=0x80000000,hesUsbEnd=Memory::base+0x8000000;
int hesUsbManaged(unsigned p){
    assert(uint64_t(p)<<hesUsbVmShift>=hesUsbFirst && (uint64_t(p)<<hesUsbVmShift)<hesUsbEnd);
    return 1;
}
int hes_host_ready(bool request){
    assert(!started && !usingMux && !usingRep && !jointCb && !Manager::pages.published && !JointTransition::held);
    loads+=request;++lookups;
    if(detachAt && lookups==detachAt)state=detached;
    if(mismatch)return -1;
    return lookups>after?1:0;
}
unsigned hes_dp_state(unsigned expected){return state==expected?mode:0;}
bool hes_dp_link_update(unsigned expected,unsigned value,bool ss){
    assert(state==expected && mode==value && !JointTransition::held);
    if(mode){
        ++updates;
        assert((hesdp::Alt::lanes(mode)==2 && started)==ss);
        assert((jointCb!=nullptr)==started);
        displayActive=hesdp::Alt::connected(value);
        if(path==DisplayFailure && started)return false;
        if(!started && updates>=holdDock)state=detached;
    }
    return true;
}
bool hes_dp_link_end(){
    if(displayActive){++links;displayActive=false;}
    return true;
}
void hes_dp_link_history(){}
void hes_wcd_history(){}
void hes_dp_report(){}
int hes_usb_repeater(bool on){
    if(on){
        assert(!displayActive && !usingRep && !usingMux && !jointCb && !started);
        usingRep=true;
        if(path==RepeatFail)return -2;
    }else{assert(!started && !usingMux);usingRep=false;}
    return 0;
}
int hes_usb_dpdm(bool on){
    if(on){
        assert(usingRep && !usingMux && !started);
        if(path==Busy)return -1;
        if(path==OtherMux)return -3;
        if(path==RoleChange)state=detached;
        usingMux=true;
    }else{assert(!started);usingMux=false;}
    return 0;
}
static const HostBinding *session;
static uint64_t window,size;
bool hes_host_start(volatile uint32_t *reg,unsigned expected,const HostBinding *map,unsigned *stage){
    *stage=(path==FailedAttach || path==DriverFailure)?6:7;
    assert(!started && expected==state && state==host && Manager::pages.published);
    assert(jointCb && Dev::registry.mask==Manager::pages.ceiling-1);
    assert(usingRep && (usingMux || path==Busy) && (Sim::hw->d[68]&0x3000)==0x1000);
    if(path==NoEarlyReset){
        assert(Sim::hw->mode==Sim::StuckHost && !Sim::hw->resetWrites);
        Sim::hw->mode=Sim::Normal;
    }
    if(path==FailedAttach || path==DriverFailure)return false;
    assert(map && !Manager::pages.mapped && !Manager::pages.nleases);
    session=map;
    const HostRequest req{
        31,41,128,8192,64,32,3,nullptr,
        [](void *,uint64_t off,uint64_t &pa,uint64_t &n){
            pa=Memory::base+0x10000+off;n=8192;return true;
        }};
    assert(session->map(session->cookie,req,window,size) && size==8192);
    assert(session->physical(session->cookie,window)==Memory::base+0x10080);
    assert(!session->physical(session->cookie,window+12288));
    started=true;reg[8]=1;reg[9]=0;return true;
}
void hes_host_observe(volatile uint32_t *reg,unsigned *){
    assert(started && reg[8]==1 && jointCb && state==host && Manager::pages.published);
    ++polls;
    if(path==LiveTimeout){
        assert(polls==1 && session && !Manager::pages.fault());
        jointCb[0x7f4/4]=1;
        assert(!session->unmap(session->cookie,31,41,window,size));
        assert(Manager::pages.fault()==4 && Manager::pages.nleases==1);
        return; // no unplug event: the worker must see the latch
    }
    state=(path==IdReturns || path==IdMissing)?(host+8):detached;
}
bool hes_host_stop(){
    assert(jointCb && Manager::pages.published);
    assert(!displayActive);
    ++stops;
    if(path==FailedClose)return false;
    if(path==LiveTimeout){
        assert(Manager::pages.fault()==4 && !(Sim::hw->host[8]&1) && (Sim::hw->host[9]&1));
        started=false;session=nullptr;return false;
    }
    if(started){
        assert(session && session->unmap(session->cookie,31,41,window,size));
        assert(!session->physical(session->cookie,window) && !Manager::pages.nleases);
        assert(jointCb[0x7f0/4]==~0u);
        session=nullptr;
    }
    if(path==IdReturns || path==IdMissing){
        Sim::hw->idGap=path==IdMissing?520:21;
        Sim::hw->resetWait=30;
        Sim::hw->idValue=~0u;
        // The Type-C generation changed while role was still Host.
        // A complete unplug is visible by the end of synchronous stop.
        assert(state==host+8);state=detached;
    }
    if(path==BadSync)jointCb[0x7f4/4]=1;
    if(path==Alien)jointLo^=4096;
    if(path==ResetOnExitStalls)Sim::hw->mode=Sim::StuckHost;
    if(path==FamilyReset){
        Sim::hw->host[8]=0;Sim::hw->host[9]=1;
        Sim::hw->host[6]=0x800;
        Sim::hw->mode=Sim::StuckHost; // extra HCRST would hang
    }
    if(path==DisplayFailure || path==DriverFailure){
        Sim::hw->loseRole=3;
        Sim::hw->resetWait=30;
    }
    started=false;return true;
}
}
static void IOSleep(unsigned ms){
    assert(!JointTransition::held);
    assert(ms!=80);
    Sim::step();
}
struct Fixture {
    Sim s;
    alignas(4096) uint32_t gr[1024]{},attr[1024]{},cb[1024]{};
    Manager port{{s.board,s.qmp,s.host},gr,attr,cb,{0x13908,0x80303,0x4ffff,0x80010,0x8ff10},true,true};
    Fixture(){
        terminal={};Memory::reset();state=host;polls=stops=mode=updates=links=0;
        loads=lookups=after=detachAt=holdDock=nextPower=parkWait=0;mismatch=false;
        usingRep=usingMux=started=false;session=nullptr;
        jointCb=nullptr;jointMapped=cb;
        gr[0]=0x002d0406;gr[8]=0x4c017e74;gr[9]=0x60000051;gr[10]=0x5211;
        gr[512]=0x80000060;gr[515]=0x40;gr[771]=0x20003;
        attr[3]=0x100ff;cb[0]=0xe0;cb[22]=0x400;
        auto &r=Dev::registry;r=hesufs::Registry{};
        r.instance=uintptr_t(&r);r.gr0=gr;r.gr1=attr;
        r.mask=0xffffffff;r.usb={r.instance,0,0,64,1,1,1,true,false,false,false,false,false};
        r.pageAvailable=[](uintptr_t,uint64_t){return false;};
        Dev::state=2;
        port.initialized=true;
        assert(port.clean());
    }
    ~Fixture(){
        assert(gr[512]==0x80000060 && !gr[768]); // UFS untouched
        if(Dev::state==3){
            assert(Dev::registry.usbQuarantined && Manager::pages.published && Memory::blocks[0]);
            // Simulated cold power-off, never done by the port manager.
            jointCb=nullptr;Manager::pages.release();
        }else{
            assert(!jointCb && !usingRep && !usingMux && !started && !Manager::pages.used);
            assert(!Manager::pages.published && Dev::registry.mask==0xffffffff);
            assert(gr[515]==0x40 && gr[771]==0x20003 && !cb[8] && !cb[9] && !cb[10] && !cb[11]);
        }
        Memory::reset();
    }
};
// Reproduce the real Mac -> USB-C display -> Mac transition. Keep the
// event and data pages pinned until DWC3 and the CB3 lease both retire.
struct DeviceMemory {
    alignas(16384) static inline uint8_t data[16384+BulkPages::bytes];
    static inline unsigned live=0;
    static uint8_t *alloc(size_t n){
        assert(n==16384 || n==BulkPages::bytes);
        const unsigned flag=n==16384?1:2;
        assert(!(live&flag));live|=flag;
        return data+(flag==1?0:16384);
    }
    static void release(uint8_t *p,size_t n){
        assert(!jointCb && (Sim::hw->d[451]&(1u<<22)) && !Sim::hw->d[256]);
        const unsigned flag=n==16384?1:2;
        assert((live&flag) && p==data+(flag==1?0:16384));
        live&=~flag;
    }
    static uint64_t translate(uint8_t *p){return 0x81000000ull+uint64_t(p-data);}
};
static unsigned delayed,stopCase,resets,settled,postReset;
static bool drainWait(unsigned us){
    assert(!JointTransition::held && jointCb && DeviceMemory::live==3);
    auto &s=*Sim::hw;
    auto &d=s.d;
    assert(s.board.parked && (s.q[0x810/4]&0x10100000)==0x10000000 && !(s.q[Qmp::ssPresent]&(1u<<24)));
    assert(!(d[449]&0x800801e0) && !(d[128]&0x140u));
    if(us==20000){
        assert((d[449]&(1u<<30)) && !d[259] && d[256] && !(d[176]&0x08020000u));
        assert(!settled && ++resets<=10 && delayed==2000);
        if(resets==3 && stopCase!=5)d[449]&=~(1u<<30);
        return true;
    }
    if(us==50000){
        assert(resets==3 && !settled++ && !(d[449]&0xc0000000));
        if(stopCase==1 || stopCase==7){d[128]|=0x140u;d[176]|=0x08020000u;}
        if(stopCase==7)d[256]=d[257]=d[258]=d[450]=d[456]=0;
        if(stopCase==8)d[256]+=4096;
        if(stopCase>=11 && stopCase<=18){
            unsigned fields=stopCase-11;
            if(!(fields&1))d[256]=0;
            d[258]=((fields&2)?0x1000:0)|((fields&4)?0x80000000u:0);
        }
        if(stopCase>=19)d[258]=0x80000000u;
        if(stopCase==19)d[259]=4;
        if(stopCase==20)d[258]=0x80002000u;
        if(stopCase==21)d[257]=1;
        if(stopCase==22)d[259]=4097;
        if(stopCase==23)d[259]=4;
        if(stopCase==24)d[523]=0x400;
        if(stopCase==26)d[259]=8;
        if(stopCase!=6 && stopCase!=19 && stopCase!=25)d[451]|=1u<<22;
        return true;
    }
    if(settled && stopCase>=19){
        assert(us==1000 && d[256]==XdciSetup243::io.events && d[258]==0x80000000u);
        ++postReset;
        if(stopCase==19){
            assert(d[259]==4 && postReset==1);
            d[259]=0;d[451]|=1u<<22;
        }
        if(stopCase==23){d[259]=0;d[256]+=4096;}
        if(stopCase==25 && postReset==50)d[451]|=1u<<22;
        return true;
    }
    assert(d[450]==7 && d[256] && d[258]==0x80001000);
    if(us==1000)++delayed;
    if(delayed==8)d[259]=4;
    if(delayed==9)d[259]=0;
    if(delayed==28 && stopCase!=1 && stopCase<5){
        d[451]|=1u<<22;
        if(stopCase==2)d[523]=0x400;
    }
    if(delayed==40 && stopCase==9)d[523]=0x400;
    if(delayed==40 && stopCase==10)jointCb[8]^=4096;
    return true;
}
static unsigned retire(Fixture &f,unsigned scenario=0){
    auto &r=Dev::registry;
    assert(!DeviceMemory::live && !jointCb && f.port.clean());
    auto &d=f.s.d;
    r.exclusive=r.coherent=r.quiescent=true;r.freePages[3]=f.cb;
    r.pageAvailable=[](uintptr_t key,uint64_t v){
        return key==8 && v>=0x81000000 && v<0x81000000+sizeof(DeviceMemory::data);
    };
    auto held=[](uintptr_t,uintptr_t key,uint64_t gen,unsigned,unsigned,unsigned,unsigned){
        return key==8 && gen==1;
    };
    stopCase=scenario;delayed=resets=settled=postReset=0;
    SetupSession243<DeviceMemory> session(r,8,1,held,f.port.handoff,d,drainWait);
    XdciSetup243::Descriptor desc{XdciSetup243::io.setup,8,0xc23};
    XdciSetup243::Addresses io{};
    assert(session.open(desc,io) && jointCb && DeviceMemory::live==3);
    r.quiescent=false;
    unsigned stage=session.control([&](auto &,auto *,auto &,auto current){
        assert(current() && session.payload());
        d[449]=0x800001e0;d[450]=7;d[456]=3;d[451]=(3u<<18);
        d[128]|=0x140;
        if(scenario==3)d[259]=4097;
        if(scenario==4)++jointLo;
        return 0x63u;
    },&f.s.board);
    unsigned result=0xe6060000u|(stage<<8)|((d[451]>>18)&15u);
    assert(result==0xe6066303u);
    if(!session.close())return 0xe6106300u|session.closeResult();
    assert(!session.closeResult() && f.s.board.parked);
    assert(!d[256] && !d[257] && d[258]==0x80000000u && !d[259]);
    if(scenario==1 || scenario==7 || scenario>=11)
        assert(delayed==2000 && resets==3 && settled==1 && session.recovered()==4);
    else assert(!scenario && delayed==28 && !resets && !session.recovered());
    assert(!jointCb && !DeviceMemory::live && r.freePages[3]==f.cb);
    r.freePages[3]=nullptr;r.exclusive=false;
    assert(!(d[128]&0x140) && !(d[176]&0x08020000u) && f.port.clean());
    return result;
}
int main(){
    for(unsigned shape=1;shape<=9;shape++){
        Fixture f;path=OK;
        auto &s=f.s;auto &p=f.port;
        assert(s.board.deviceSession(false) && p.tune(true) && p.core.resetDevice() &&
               p.core.startPeripheral());
        assert(retire(f,0)==0xe6066303u && p.clean());
        s.d[448]|=0x3f8;s.disturbed=shape;
        const unsigned result=p.parkPort();
        if(shape<=2){
            if(result)fprintf(stderr,"handoff shape %u: %08x\n",shape,result);
            assert(!result && s.board.phySuspended && !s.phy[Qmp::pwr]);
            s.disturbed=0;
            assert(p.tune(true) && p.core.resetDevice() && p.core.startPeripheral());
        }else{
            assert(result && (result&0xffff0000u)==0xe60b0000u);
            assert(s.phy[Qmp::pwr] && s.board.ss && (s.gcc[28]&1) && !(s.q[Qmp::select]&9));
            s.disturbed=0;
        }
    }
    puts("HES warm handoff, live DSTS and PCS change, foreign owners and active DMA guards OK");
    for(unsigned shape:{0u,1u,2u,3u,4u,5u}){
        Fixture f;path=OK;
        auto &s=f.s;auto &p=f.port;
        assert(s.board.deviceSession(false) && p.tune(true) && p.core.resetDevice() &&
               p.core.startPeripheral());
        s.d[448]|=0x3f8;
        assert(retire(f,shape&1)==0xe6066303u && p.clean());
        if(shape==0){s.d[128]|=0x140;s.d[176]|=0x08020000u;}
        if(shape==1)s.phy[0]=2;
        if(shape==2)s.d[523]=0x400;
        if(shape==3)s.mode=Sim::GateStuck;
        if(shape==4)s.d[128]|=0x80000000u;
        const unsigned result=p.parkPort();
        if(shape==1){assert(result==0xe60b1004 && s.phy[0]==2);continue;}
        if(shape==2 || shape==4){assert(result==0xe60b1002 && (s.d[448]&0x3f8));continue;}
        if(shape==3){assert(result==0xe60b3807 && !s.board.laneReady());continue;}
        assert(!result && s.board.phySuspended && !(s.d[448]&0x3ff) && p.clean());
        // Detached -> standby -> changed plug orientation -> fresh SS.
        assert(!p.parkPort() && !s.phy[Qmp::pwr]);
        s.pin[1]^=1;
        assert(p.tune(true) && s.board.ss && s.phy[4]==3 && p.core.resetDevice());
        assert(p.core.startPeripheral() && s.board.laneReady());
    }
    puts("HES E60B: halted UDC, late suspend, stale address, combo park, CC flip and BUSY protection OK");
    for(unsigned shape=11;shape<=19;++shape){
        Fixture f;path=OK;
        assert(retire(f,shape)==0xe6066303u && f.port.clean());
        assert(postReset==(shape==19));
    }
    {Fixture f;path=OK;assert(retire(f,25)==0xe6066303u && postReset==50);}
    for(unsigned failure:{2u,3u,4u,5u,6u,8u,9u,10u,20u,21u,22u,23u,24u,26u}){
        Fixture f;path=OK;
        unsigned at[]={0,0,8,5,0x12,0xe,0x1b,0,0x18,0xc,0xc,
                       0,0,0,0,0,0,0,0,0,0x1e,0x18,0x1f,0x18,0x19,0,0x1f};
        assert(retire(f,failure)==(0xe6106300u|at[failure]));
        assert(DeviceMemory::live==3 && jointCb==f.cb && !f.port.clean());
        if(failure==8 || failure==23)assert(f.s.d[256]==XdciSetup243::io.events+4096);
        if(failure==20)assert(f.s.d[258]==0x80002000u);
        if(failure==21)assert(f.s.d[257]==1);
        if(failure==24 || failure==26)assert(postReset==50);
        // Simulated power cycle only. A failed detach retains the pages.
        jointCb=nullptr;DeviceMemory::live=0;
        f.gr[515]=0x40;f.gr[771]=0x20003;
        f.cb[8]=f.cb[9]=f.cb[10]=f.cb[11]=0;
    }
    for(int bits:{12,14})for(auto which:{OK,Busy,OtherMux,RepeatFail,Stopped,TornDown,
                                        FailedClose,FailedAttach,BadSync,AllocFail,RoleChange,Alien,LiveTimeout}){
        hesUsbVmShift=bits;path=which;Fixture f;
        if(path==Stopped)f.s.host[4]=0;
        if(path==TornDown)f.attr[3]=0;
        if(path==AllocFail)Memory::stop=0;
        bool safe=f.port.runHost(host);
        if(path==FailedClose || path==BadSync || path==Alien || path==LiveTimeout){
            if(path==FailedClose || path==LiveTimeout)assert(f.port.core.halted() && !f.port.core.resetHost);
            if(path==FailedClose)assert(f.port.core.failure==0x205);
            if(path==LiveTimeout)assert(f.port.core.failure==0x304);
            assert(!safe && Dev::state==3 && stops==1 && Manager::pages.published);continue;
        }
        assert(safe && f.port.clean());
        assert(polls==unsigned(path==OK || path==Busy));
        assert(stops==unsigned(polls || path==FailedAttach));
        if(path==OK){
            state=host;f.s.pin[1]=1;
            assert(f.port.runHost(host) && polls==2 && f.port.clean());
        }
    }
    for(bool running:{false,true}){
        Fixture f;path=OK;unsigned tries=0;
        const auto rc=f.port.work([&](){
            assert(!tries++);state=host;
            if(running)f.s.host[8]=1;else f.s.host[8+6]=64;
            return 0xe6066300u;
        },[]{return true;});
        assert(rc==(running?0xe60a0101u:0xe60a0102u));
        assert(!updates && !polls && !links && !stops && !f.s.resetWrites);
        assert(Dev::state==3 && jointCb && Dev::registry.usbQuarantined);
        assert(f.s.host[8]==unsigned(running) && f.s.host[8+6]==(running?0u:64u));
    }
    // aj79f8: mouse attached, no DP, new generation 4->4 then detach.
    // Stop before freeing any mapping on real loss. A temporary blank
    // signature permits exactly one reset and the normal Mac replug.
    for(auto which:{IdReturns,IdMissing})for(bool ss:{false,true}){
        Fixture f;path=which;f.port.superAllowed=ss;unsigned tries=0;
        const unsigned rc=f.port.work([&](){
            if(!tries++){state=host;return 0xe6066300u;}
            assert(state==again && !jointCb && !displayActive && Dev::state==0);
            Dev::state=2;
            return 46u;
        },[]{return true;});
        assert(!updates && polls==1 && !links && stops==1 && f.s.resetWrites==1);
        if(which==IdMissing){
            assert(rc==0xe60a0114 && terminal.result==rc && tries==1);
            assert(Dev::registry.usbQuarantined && jointCb && Manager::pages.published);
            assert(terminal.cause==2 && terminal.start==7 && !terminal.display && terminal.reset==3);
            assert(terminal.previous==4 && terminal.next==4 && (terminal.checks&4095)==511);
        }else assert(rc==46 && tries==2 && !terminal.result && f.port.clean());
    }
    puts("HES aj79f8: OTG mouse 7/0/3 4->4 ID loss, pinned failure and Mac reconnect OK");
    // URDGes: both exits can report HostResetOwner. Preserve the
    // initial cause and the last DP phase across monitor -> Mac.
    for(auto which:{DriverFailure,DisplayFailure,FamilyReset})
    for(unsigned pin:{3u,4u,5u,6u})for(unsigned polarity:{0u,256u}){
        Fixture f;path=which;unsigned tries=0;
        mode=pin|(hesdp::Alt::pinMux(pin)<<6)|polarity|hesdp::Alt::hpd;
        auto run=[&](){
            if(!tries++){state=host;return 0xe6066300u;}
            assert(path==FamilyReset && state==again && !jointCb && Dev::state==0);
            Dev::state=2;
            return 46u;
        };
        const unsigned rc=f.port.work(run,[]{return true;});
        if(which==FamilyReset){
            assert(rc==46 && f.port.clean() && tries==2 && !terminal.result);
            assert(!f.s.resetWrites && f.port.core.retiredClean && stops==1);
        }else{
            assert(rc==0xe60a0114 && terminal.result==rc && tries==1);
            assert(Dev::registry.usbQuarantined && jointCb && Manager::pages.published);
            assert(terminal.previous==4 && terminal.next==4 && terminal.reset==3);
            assert((terminal.checks&0xfff)==0x7ff && f.s.resetWrites==1);
            assert(terminal.cause==(which==DriverFailure?1u:3u));
            assert(terminal.start==(which==DriverFailure?6u:7u));
            assert(terminal.display==(which==DriverFailure?0u:4u));
            state=again;
            assert(terminal.result==rc && terminal.next==4 && Dev::state==3);
        }
    }
    puts("HES E60A0114: prior family reset, distinct exit cause, retained local state and replug OK");
    // YGn1MX E60A000C. An extra HCRST before handing a fresh idle
    // controller to the family prevents even the first DP update.
    for(auto which:{NoEarlyReset,ResetOnExitStalls})
    for(unsigned pin:{3u,4u,5u,6u})for(unsigned polarity:{0u,256u}){
        Fixture f;path=which;unsigned tries=0;
        mode=pin|(hesdp::Alt::pinMux(pin)<<6)|polarity|hesdp::Alt::hpd;
        auto run=[&](){
            if(!tries++){
                state=host;
                if(path==NoEarlyReset)f.s.mode=Sim::StuckHost;
                return 0xe6066300u;
            }
            assert(state==again && !jointCb && !displayActive && Dev::state==0);
            Dev::state=2;
            return 46u;
        };
        const unsigned rc=f.port.work(run,[]{return true;});
        assert(updates==1 && polls==1 && links==1 && stops==1 && f.s.resetWrites==1);
        if(which==NoEarlyReset){
            assert(rc==46 && tries==2 && f.port.clean());
        }else{
            assert(rc==0xe60a0111 && tries==1 && Dev::state==3 && jointCb);
            assert(Dev::registry.usbQuarantined && Manager::pages.published);
        }
    }
    puts("HES E60A000C: C/D/E/F, both orientations, first DP callback, reset on detach and stuck DMA isolation OK");
    for(unsigned scenario=0;scenario<6;scenario++){
        Fixture f;path=OK;after=500;
        if(scenario==0)after=205;
        if(scenario==1)detachAt=12;
        if(scenario==2)mismatch=true;
        if(scenario==3)mode=0x2c4;
        if(scenario==4)after=0;
        unsigned watch=~0u;
        assert(f.port.waitHost(host,watch)==(scenario==0 || scenario==4));
        assert(watch==(scenario==3?20u:0u));
        unsigned queries[]={206,12,1,21,1,321},requests[]={3,1,1,2,1,4};
        assert(lookups==queries[scenario] && loads==requests[scenario]);
        assert(!polls && !stops && !started && !jointCb && f.port.clean());
    }
    {Fixture f;path=OK;unsigned tries=0;after=55;
     auto deviceRun=[&](){
         ++tries;
         if(tries==1){state=host;return 0xe6066300u;}
         assert(Dev::state==0 && state==again && !jointCb && !f.port.core.isHost() && !f.port.usb2);
         Dev::state=2;
         return 42u;
     };
     assert(f.port.work(deviceRun,[]{return true;})==42 && tries==2 && polls==1 && stops==1);}
    {Fixture f;path=OK;state=device;unsigned tries=0;f.port.epoch=generationOf(state);
     assert(f.port.tune(true) && f.s.board.ss);
     auto deviceRun=[&](){
         if(!tries++)return 0xe6066400u;
         assert(Dev::state==0 && f.port.usb2 && f.port.tune(false) && !f.s.board.ss);
         Dev::state=2;
         return 43u;
     };
     assert(f.port.work(deviceRun,[]{return true;})==43 && tries==2);}
    for(unsigned start:{0u,1u,2u})for(bool dock:{false,true})
    for(bool dual:{false,true})for(bool hpd:{false,true}){
        Fixture f;path=OK;unsigned tries=0;
        unsigned beforeDp=0;
        mode=(dual?0xc4:0x83)|(hpd?512:0);
        auto run=[&](){
            if(!tries++){
                if(start==2)f.s.mode=Sim::MaskLane;
                assert(f.s.board.deviceSession(false) && f.port.tune(start!=0) &&
                       f.s.board.ss==(start!=0) && f.port.core.resetDevice() &&
                       f.port.core.startPeripheral());
                state=dock?host:unsigned(Role::Display)|40;
                f.s.pin[1]^=1;
                const unsigned residual=11u+(dock?4u:0)+(dual?2u:0)+(hpd?1u:0);
                const unsigned code=retire(f,start==1?(hpd?(dual?7u:1u):0u):residual);
                beforeDp=f.s.udeviceResets;
                if(!dock)f.s.disturbed=1;
                return code;
            }
            assert(!jointCb && state==again && Dev::state==0);
            if(!dock)assert(beforeDp==f.s.udeviceResets);
            f.s.disturbed=0;
            assert(f.s.board.parked && f.port.tune(true) && f.port.core.resetDevice());
            assert(f.port.core.startPeripheral() && f.s.board.ss);
            Dev::state=2;
            return 44u;
        };
        assert(f.port.work(run,[]{return true;})==44 && tries==2);
        assert(updates==1 && polls==unsigned(dock) && links==unsigned(hpd));
    }
    // F5YoQz: a full DP disconnect, VBUS only (66) then DFP (75).
    // Also exercise a second unplug while charging, HPD, and a new host.
    for(unsigned final:{75u,detached,unsigned(Role::Display)|72,host}){
        Fixture f;path=OK;unsigned tries=0;
        auto run=[&](){
            if(!tries++){
                assert(f.s.board.deviceSession(false) && f.port.tune(true) &&
                       f.port.core.resetDevice() && f.port.core.startPeripheral());
                nextPower=final;state=detached;
                return retire(f);
            }
            assert(state==(final==75?75:again) && !jointCb && Dev::state==0 && !f.port.usb2);
            assert(!parkGadget(roleOf(state)) && f.port.tune(true) && f.s.board.ss);
            assert(f.port.core.resetPeripheral() && f.port.core.startPeripheral());
            Dev::state=2;return 46u;
        };
        assert(f.port.work(run,[]{return true;})==46 && tries==2 && parkWait>=2);
        assert(polls==unsigned(final==host));
    }
    puts("HES F5YoQz: VBUS-only 66 parks with no DMA, data role 75 requests SS, unplug/HPD/host OK");
    for(unsigned late=0;late<5;late++)for(bool dual:{false,true}){
        Fixture f;path=late==3?FailedAttach:OK;unsigned tries=0;
        mode=(dual?0xc4:0x83)|512;
        holdDock=620;after=late==1?900:25;
        if(late==2)detachAt=26;
        if(late==4)mismatch=true;
        auto run=[&](){
            if(!tries++){state=host;return 0xe6066300u;}
            assert(!jointCb && state==again && Dev::state==0 && !displayActive);
            Dev::state=2;
            return 45u;
        };
        assert(f.port.work(run,[]{return true;})==45 && tries==2);
        assert(polls==unsigned(!late) && stops==unsigned(!late || late==3));
        assert(links==(late==0 || late==3?2u:1u));
        if(!late)assert(updates==51 && loads==3);
        if(late==1)assert(lookups==81 && loads==4);
        if(late==2)assert(lookups==26);
        if(late==3)assert(lookups==28);
        if(late==4)assert(lookups==1);
    }
    puts("HES E6106318 reset, 8 queue layouts, late event, timeout and foreign DMA retention OK");
    puts("HES DP-first dock, late xHCI, unplug, failed attach and display-only fallback OK");
    puts("HES USB 0x63 device shutdown, 28 ms halt, late events, DMA retention, display and reconnect OK");
    puts("HES DP-only + xHCI DP2/DP4 and HPD lifetime OK");
    puts("HES OTG USB3/device/OTG/replug, 4K/16K CB3, timeout quarantine and UFS isolation OK");
}
