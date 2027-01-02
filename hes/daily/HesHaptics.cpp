// HES-W00 dedicated QUP4 SE3. Reset/clock grants are scoped to each
// transaction. Bring-up only reads identity registers and never plays.
#include <kern/thread.h>
#include <kern/sched_prim.h>
#include "HesGeniWire.h"
#include "HesAw.h"
#ifdef HES_PUBLIC_CI_WAVE_RUNTIME
extern "C" {
__attribute__((section("__DATA,__data"))) uint8_t hesAwWave[1098] = {'H','E','S','W','A','V','0','1'};
__attribute__((section("__DATA,__data"))) uint32_t hesAwWaveLoaded = 0xFFFFFFFFu;
}
#endif
extern "C" bool hes_haptic_hid(unsigned);
extern "C" void hes_record(const char *);
extern "C" unsigned hes_panel_dark;
namespace {
using namespace hes;
struct HapticPort : GeniWire {
    static constexpr unsigned votes=0x23c00000u; // APCS 22..25 and 29
    IoWindow gcc,ahb,branch,sda,scl,reset[2];
    uint32_t granted=0,pads[2]={},rstCfg=0,rstVal=0;
    unsigned acquired=0,rstMask=0,serial=0;
    uint32_t clockCfg=0;
    int resetting=-1;
    bool mapped(){
        return gcc.map(0x152000) && ahb.map(0x123000) && branch.map(0x1a9000) &&
            sda.map(0xf100000+121*4096) && scl.map(0xf100000+84*4096) &&
            reset[0].map(0xf100000+aw::resetPin(0)*4096) &&
            reset[1].map(0xf100000+aw::resetPin(1)*4096) && regs.map(0x1a8c000,0x4000);
    }
    bool clock(){
        if(!hes_gcc_update(gcc.base,0x18,votes,votes,&granted))return false;
        for(unsigned n=0;n<100;n++){
            const unsigned halt=ahb.read(0x548)|ahb.read(0x54c)|ahb.read(0x550)|ahb.read(0x564)|branch.read(0x3b8);
            if(!(halt>>31)){
                if(branch.read(0x3c8)&1u)return false;
                clockCfg=branch.read(0x3cc);
                serial=aw::serialDiv(clockCfg,branch.read(0x3d0),branch.read(0x3d4));
                return serial && !(branch.read(0x3c8)&1u) && branch.read(0x3cc)==clockCfg;
            }
            IODelay(10);
        }
        return false;
    }
    bool select(unsigned side){
        if(!serial || (branch.read(0x3c8)&1u) || branch.read(0x3cc)!=clockCfg)return false;
        const bool xo=(clockCfg&0x371fu)<=1;
        return prepare(aw::address(side),xo?1000:400,xo?0:serial);
    }
    bool open(unsigned side,bool *defer=nullptr){
        if(side>1)return false;
        if(!clock() || !idle()){
            if(defer)*defer=true;
            return false;
        }
        uint32_t desired[2]={};
        pads[0]=sda.read(0);pads[1]=scl.read(0);
        if(!aw::pad(pads[0],2,desired[0]) || !aw::pad(pads[1],1,desired[1]))return false;
        acquired=1;
        if(!sda.update(0,aw::padMask,desired[0]))return false;
        acquired=2;
        if(!scl.update(0,aw::padMask,desired[1]) || !select(side))return false;
        return true;
    }
    bool enable(unsigned side){
        if(side>1 || resetting>=0)return false;
        auto &r=reset[side];
        rstCfg=r.read(0);rstVal=r.read(4);
        uint32_t active=0;
        if(rstVal==~0u || !aw::resetPad(side,rstCfg,rstMask,active))return false;
        const bool owned=!(rstCfg&0x800u) || (rstCfg&0x1000u);
        if(owned && !(rstCfg&0x3cu) && (rstCfg&0x200u) && (rstVal&2u))return true;
        resetting=int(side);
        if(!r.update(4,2u,0) || !r.update(0,rstMask,active))return false;
        IOSleep(2);
        if(!r.update(4,2u,2u))return false;
        IOSleep(8);
        return true;
    }
    void releaseReset(){
        if(resetting<0)return;
        auto &r=reset[resetting];
        r.update(4,2u,0);
        r.update(0,rstMask,rstCfg);
        r.update(4,2u,rstVal);
        resetting=-1;
    }
    void close(){
        releaseReset();
        if(acquired==2)scl.update(0,aw::padMask,pads[1]);
        if(acquired)sda.update(0,aw::padMask,pads[0]);
        if(granted)hes_gcc_update(gcc.base,0x18,granted,0,nullptr);
        acquired=0;granted=0;ready=false;
    }
};
struct Unit {
    uint16_t id[2];
    unsigned present,pending[2],pulses[2],errors,blocked,ticket,probe;
    uint64_t last[2];
};
Unit unit;
unsigned workerStarted;
constexpr unsigned cancel=255;
void wake(){
    __atomic_add_fetch(&unit.ticket,1u,__ATOMIC_RELEASE);
    thread_wakeup(event_t(&unit.ticket));
}
bool cancelled(unsigned side){
    return __atomic_load_n(&hes_panel_dark,__ATOMIC_ACQUIRE) ||
        __atomic_load_n(&unit.pending[side],__ATOMIC_ACQUIRE)==cancel;
}
using Motor=aw::Device<HapticPort>;
// After reset, the second actuator can be later to acknowledge its own
// address. Retry only an unsuccessful identity read on an idle SE22.
// Never reset twice, probe another address, or retry a rejected chip ID.
bool identify(Motor &d){
    if(d.probe())return true;
    if(!d.readFailed())return false;
    IOSleep(3);
    return d.b.idle() && d.b.select(d.side) && d.probe();
}
void hapticLog(const char *kind,unsigned side,unsigned stage,unsigned id,unsigned detail){
    char row[88];
    snprintf(row,sizeof row,"MARK DAILY HAPTIC%s %u %u %u %u",kind,side,stage,id,detail);
    hes_record(row);
}
// A controller reset invalidates RAM. The first explicit request reloads
// and compares the image. Never use a stale ID, loop count or gain.
bool click(HapticPort &bus,unsigned side,unsigned gain){
    Motor d{bus,side};
    auto fail=[&](unsigned stage,unsigned detail=0){
        hapticLog("PLAY",side,stage,d.id,detail);return false;
    };
    if(!bus.open(side))return fail(1);
    if(!bus.enable(side))return fail(2);
    if(!identify(d) || d.id!=unit.id[side])return fail(3,d.probeStatus);
    if(!d.load())return fail(4);
    if(cancelled(side))return true;
    if(!d.start(d.gain(gain)))return fail(5);
    const uint64_t start=wireTimeUs();
    bool confirmed=false,io=true,aborted=false;
    uint8_t state=0;
    for(unsigned n=0;n<aw::durationMs+3;n++){
        if((aborted=cancelled(side)) || wireTimeUs()-start>=(aw::durationMs+3)*1000)break;
        IOSleep(1);
        if(!d.observe(state)){io=false;break;}
        if(!confirmed && Motor::playing(state)){
            confirmed=true;
            __atomic_add_fetch(unit.pulses+side,1u,__ATOMIC_RELAXED);
        }
        if(confirmed && !state)break;
    }
    const bool ended=d.idle() || d.stop();
    if(!io || !ended)return fail(io?7:6,state);
    if(!confirmed && !aborted)return fail(8,state);
    hapticLog("PLAY",side,aborted?9:0,d.id,confirmed?7:state);
    return true;
}
void work(void *,wait_result_t){
    HapticPort port{};
    if(!port.mapped()){
        hes_record("MARK DAILY HAPTICERR 1 0 0");
        __atomic_store_n(&workerStarted,0u,__ATOMIC_RELEASE);
        return;
    }
    aw::ProbeSet probes{};
    unsigned present=0;
    bool first=true;
    for(;;){
        const unsigned ticket=__atomic_load_n(&unit.ticket,__ATOMIC_ACQUIRE);
        if(first || __atomic_load_n(&unit.probe,__ATOMIC_ACQUIRE)==2){
            first=false;
            for(unsigned i=0;i<2;i++){
                if(__atomic_load_n(&hes_panel_dark,__ATOMIC_ACQUIRE) || !probes.due(i))continue;
                unsigned stage=0;
                if(!probes.verified(i)){
                    Motor d{port,i};
                    bool defer=false;
                    stage=!port.open(i,&defer)?1u:!port.enable(i)?2u:
                        !identify(d)?2u+d.probeStatus:0u;
                    port.close();
                    if(stage){
                        probes.finish(i,defer);
                        hapticLog("PROBE",i,stage,d.id,probes.attempts[i]);
                        continue;
                    }
                    unit.id[i]=d.id;
                    probes.identify(i);
                }
                if(!hes_haptic_hid(i))stage=9;
                probes.publish(i,!stage);
                if(!stage){
                    present|=1u<<i;
                    __atomic_store_n(&unit.present,present,__ATOMIC_RELEASE);
                }
                hapticLog("PROBE",i,stage,unit.id[i],probes.attempts[i]);
            }
            // The existing service tick schedules retries. No polling or
            // sleeping in the path servicing an already attached side.
            __atomic_store_n(&unit.probe,probes.remaining?1u:0u,__ATOMIC_RELEASE);
            if(!present && !probes.remaining){hes_record("MARK DAILY HAPTICERR 2 0 0");return;}
        }
        for(unsigned side=0;side<2;side++){
            const unsigned level=__atomic_exchange_n(unit.pending+side,0u,__ATOMIC_ACQ_REL);
            if(!level || level==cancel)continue;
            const uint64_t now=wireTimeUs();
            if(cancelled(side) || (unit.last[side] && now-unit.last[side]<75000)){
                __atomic_add_fetch(&unit.blocked,1u,__ATOMIC_RELAXED);
                continue;
            }
            unit.last[side]=now;
            bool played=click(port,side,level);
            port.close();
            if(!played)__atomic_add_fetch(&unit.errors,1u,__ATOMIC_RELAXED);
        }
        if(ticket!=__atomic_load_n(&unit.ticket,__ATOMIC_ACQUIRE))continue;
        if(assert_wait(event_t(&unit.ticket),THREAD_UNINT)!=THREAD_WAITING)continue;
        if(ticket!=__atomic_load_n(&unit.ticket,__ATOMIC_ACQUIRE))
            (void)clear_wait(current_thread(),THREAD_AWAKENED);
        else (void)thread_block(THREAD_CONTINUE_NULL);
    }
}
}
extern "C" bool hes_haptic_request(unsigned side,unsigned trigger,unsigned level){
    hes::aw::Request r{};
    if(side>1 || trigger>255 || level>100 || !r.parse(uint8_t(trigger),uint8_t(level)))return false;
    if(r.event==hes::aw::Event::None)return true;
    if(!(__atomic_load_n(&unit.present,__ATOMIC_ACQUIRE)&(1u<<side)))return false;
    if(r.event==hes::aw::Event::Click){
        unsigned empty=0;
        if(cancelled(side) || !__atomic_compare_exchange_n(unit.pending+side,&empty,unsigned(r.level),
            false,__ATOMIC_ACQ_REL,__ATOMIC_RELAXED))return false;
    }else __atomic_store_n(unit.pending+side,cancel,__ATOMIC_RELEASE);
    wake();
    return true;
}
extern "C" void hes_haptic_tick(unsigned second){
    if(second<28)return;
    if(!__atomic_load_n(&hes_panel_dark,__ATOMIC_ACQUIRE) &&
       !__atomic_exchange_n(&workerStarted,1u,__ATOMIC_ACQ_REL)){
        thread_t t=nullptr;
        if(kernel_thread_start(work,nullptr,&t)==KERN_SUCCESS)thread_deallocate(t);
        else{
            __atomic_store_n(&workerStarted,0u,__ATOMIC_RELEASE);
            hes_record("MARK DAILY HAPTICERR 3 0 0");
        }
    }
    else if(!__atomic_load_n(&hes_panel_dark,__ATOMIC_ACQUIRE)){
        unsigned awaiting=1;
        if(__atomic_compare_exchange_n(&unit.probe,&awaiting,2u,false,__ATOMIC_ACQ_REL,__ATOMIC_RELAXED))wake();
    }
    if(!__atomic_load_n(&workerStarted,__ATOMIC_ACQUIRE) || second%30!=23)return;
    const auto val=[](unsigned *p){return __atomic_load_n(p,__ATOMIC_ACQUIRE);};
    const auto mask=val(&unit.present);
    char text[112];
    snprintf(text,sizeof text,"MARK DAILY HAPTIC %u %u %u %u %u %u %u",mask,
        mask&1?unit.id[0]:0,mask&2?unit.id[1]:0,val(unit.pulses),val(unit.pulses+1),
        val(&unit.errors),val(&unit.blocked));
    hes_record(text);
}
