// SPDX-License-Identifier: BSD-2-Clause-Patent
// HES only. Included beside the WCN / eUSB2 SPMI v8 helpers. All work runs
// on the single daily service worker, never the rendering or interrupt path.
#include <IOKit/IOPlatformExpert.h>
#include <kern/clock.h>
#include <kern/thread.h>
#include <kern/sched_prim.h>
#include "HesFan.h"
#include "HesRgbAbi.h"
extern "C" {
void hes_rgb_fan(const HesFanReadout *);
int hes_try_spmi();
void hes_leave_spmi();
void hes_record(const char *);
#ifdef HES_CHASSIS_TEMP
extern unsigned hes_fan_thermal;
#endif
}
namespace {
namespace aux=hes::chassis;
struct HesChassis {
    Win core{},owner[2]{};
    unsigned count[2]{};
    struct Channel {
        Win observer{},command{};
        unsigned apid=~0u;
        uint8_t type=0,sub=0,seenType=0,seenSub=0,reason=0;
    } channels[aux::Count]{};
    aux::Fan fan{};
    int led=0;
    bool start(){
        if(!core.va && !mapWin(core,kSpmiCore,0xc000))return false;
        if(core.va[0]!=0x80000001 || (core.va[1]&8191)!=2048)return false;
        // Owner windows are mapped on first use, with the observed span.
        // Never widen a previously mapped array if the controller changes
        // its geometry during a restart.
        const unsigned observed=core.va[2]&8191;
        if(!observed || observed>6144 || (count[1] && count[1]!=observed))return false;
        count[0]=2048;count[1]=observed;
        return true;
    }
    bool match(aux::Line pin,unsigned index)const{
        __asm__ volatile("dsb sy" ::: "memory");
        unsigned bus=aux::bus(pin),base=bus?2048:0;
        return index>=base && index<base+count[bus] &&
            core.va[0]==0x80000001 && (core.va[1]&8191)==2048 &&
            (core.va[2]&8191)==count[1] &&
            (core.va[(kSpmiChnlMap-kSpmiCore)/4+index]&8191)==aux::ppid[pin] &&
            !(owner[bus].va[index-base]&7);
    }
    bool identify(aux::Line pin){
        auto &q=channels[pin];
        q.seenType=q.seenSub=q.reason=0;
        auto fail=[&](unsigned step){q.reason=step;return false;};
        if(!start())return fail(1);
        const unsigned bus=aux::bus(pin),first=bus?2048:0;
        auto &owners=owner[bus];
        if(!owners.va && !HesSpmiRepeater::window(owners,bus?kSpmiChnlOwner1:0xc42a000u,count[bus]*4u))return fail(2);
        auto scan=[&](){
            aux::ApidSelection route;
            for(unsigned i=first;i<first+count[bus];++i){
                if((core.va[(kSpmiChnlMap-kSpmiCore)/4+i]&8191)!=aux::ppid[pin])continue;
                route.consider(i,owners.va[i-first]);
            }
            return route;
        };
        const auto selected=scan();
        const unsigned apid=selected.apid;
        if(apid==~0u)return fail(selected.matches?4:3);
        if(selected.matches>1){
            // Repeat only the ambiguous boot probe. Never rescan the
            // entire arbiter on each tachometer sample.
            const auto check=scan();
            if(check.apid!=apid || check.matches!=selected.matches ||
               check.owned!=selected.owned)return fail(5);
        }
        if(!match(pin,apid))return fail(6);
        if(q.apid!=~0u && apid!=q.apid)return fail(6);
        q.apid=apid;
        if(!q.observer.va && !HesSpmiRepeater::window(q.observer,0xc4c0000ull+apid*32u,32))return fail(7);
        if(!q.command.va && !HesSpmiRepeater::window(q.command,kSpmiChnls+apid*512u,512))return fail(8);
        if(!read(pin,4,q.seenType) || !read(pin,5,q.seenSub))return fail(9);
        if(!aux::identity(pin,q.seenType,q.seenSub))return fail(10);
        if(q.type && (q.seenType!=q.type || q.seenSub!=q.sub))return fail(11);
        q.type=q.seenType;q.sub=q.seenSub;
        return true;
    }
    bool mayRetry(aux::Line pin)const{
        // Missing ownership, unstable or changed channels and a failed
        // hardware ID check require review. Never write to them.
        const auto why=channels[pin].reason;
        return why<=3 || (why>=7 && why<=9);
    }
    // Independent APIDs. Never hold the power-key/watchdog guard across a
    // sleep, between samples, or while waiting for the bus 1 controller.
    struct Guard {
        IOLock *lock=nullptr;
        bool held=false;
        explicit Guard(aux::Line pin,bool fast=false){
            if(aux::bus(pin)){
                lock=getLock();
                if(lock){IOLockLock(lock);held=true;}
            }else{
                held=hes_try_spmi();
                // Only retry the guard, before submitting any operation.
                // A missed tach sample must never be filled by waiting.
                for(unsigned i=0;!held && !fast && i<3;++i){
                    IOSleep(1);held=hes_try_spmi();
                }
            }
        }
        ~Guard(){if(lock)IOLockUnlock(lock);else if(held)hes_leave_spmi();}
    };
    uint8_t subtype(aux::Line pin)const{return channels[pin].sub;}
    bool read(aux::Line pin,uint8_t off,uint8_t &value,bool *busy=nullptr){
        Guard gate(pin,pin==aux::Tach && off==0x10);
        if(busy)*busy=!gate.held;
        auto &q=channels[pin];
        return gate.held && q.observer.va && match(pin,q.apid) &&
               !spmiRead8(q.observer.va,32,0,off,&value);
    }
    bool write(aux::Line pin,uint8_t off,uint8_t v){
        if(!aux::writable(pin,off))return false;
        Guard gate(pin);
        auto &q=channels[pin];
        return gate.held && q.command.va && q.type && match(pin,q.apid) &&
               !spmiWrite8(q.command.va,512,0,off,v);
    }
    bool pair(unsigned value){
        // EXT_WRITEL, byte-count minus one. A single write updates both
        // bytes of LPG PWM_VALUE, matching .117 regmap_bulk_write.
        auto &q=channels[aux::Lpg];
        Guard gate(aux::Lpg);
        if(!gate.held || !q.command.va || !q.type || value>1023 || !match(aux::Lpg,q.apid))return false;
        volatile uint32_t *ch=q.command.va;
        ch[0x10/4]=value;
        ch[0]=(0x44<<4)|1u;
        __asm__ volatile("dsb sy" ::: "memory");
        return !spmiWait(ch);
    }
    static uint64_t micros(){
        uint64_t ns=0;
        absolutetime_to_nanoseconds(mach_absolute_time(),&ns);
        return ns/1000;
    }
    int measure(bool requireStill=false){
        aux::Capture sample;
        const uint64_t start=micros();
        for(unsigned i=0;i<150;++i){
            uint8_t status=0;
            bool busy=false;
            const bool ok=read(aux::Tach,0x10,status,&busy);
            const uint64_t when=micros();
            if(!ok){
                if(!busy)return -1;
                // The missed point is neither low nor a rising edge. A
                // sufficiently sampled moving rotor can still yield RPM.
                if(requireStill)return aux::tachBusy;
                sample.missed=true;
            }else{
                if(requireStill && sample.started && sample.high!=bool(status&1))return -1;
                if(!sample.add(when,status&1))break;
            }
            if(when-start>=aux::Capture::length)return sample.rpm(true);
            uint64_t deadline;
            clock_interval_to_deadline(220,1000,&deadline);
            if(assert_wait_deadline(event_t(&sample),THREAD_UNINT,deadline)!=THREAD_WAITING)return -1;
            (void)thread_block(THREAD_CONTINUE_NULL);
        }
        return sample.rpm(false);
    }
} chassis;
aux::LampPower lampSupply;
}
extern "C" int hes_light_power(){
    lampSupply.sample(chassis,0);
    return chassis.led=lampSupply.result;
}
static unsigned fanManualMode=0,fanManualPct=0;
extern "C" int hes_fan_set(uint32_t mode,uint32_t pct){
    if(mode>1u || (pct!=0u && (pct<20u || pct>100u)))return 0;
    __atomic_store_n(&fanManualPct,pct,__ATOMIC_RELEASE);
    __atomic_store_n(&fanManualMode,mode,__ATOMIC_RELEASE);
    return 1;
}
extern "C" void hes_rgb_power_status(int);
extern "C" void hes_fan_tick(unsigned sec){
    if(lampSupply.sample(chassis,sec) && chassis.led!=lampSupply.result){
        chassis.led=lampSupply.result;
        hes_rgb_power_status(chassis.led);
        char status[64];
        snprintf(status,sizeof status,"MARK DAILY RGBPOWER %d %u %u",chassis.led,
            lampSupply.failures,unsigned(lampSupply.readOnly));
        hes_record(status);
    }
    auto &f=chassis.fan;
    unsigned sample=0;
#ifdef HES_CHASSIS_TEMP
    sample=__atomic_load_n(&hes_fan_thermal,__ATOMIC_ACQUIRE);
#endif
    const unsigned mMode=__atomic_load_n(&fanManualMode,__ATOMIC_ACQUIRE);
    const unsigned mPct=__atomic_load_n(&fanManualPct,__ATOMIC_ACQUIRE);
    const unsigned old=f.duty;
    const auto before=f.fault;
    const unsigned probes=f.attempts;
    const int last=f.rpm;
    f.tick(chassis,sec,sample,mMode,mPct);
    if(f.contention || (f.paused && before!=f.fault)){
        char busy[64];
        snprintf(busy,sizeof busy,"MARK DAILY FANBUSY %u %u %u",f.contention,f.pauses,unsigned(f.paused));
        hes_record(busy);
    }
    const bool emit=sec%30==23 || probes!=f.attempts || before!=f.fault || f.duty!=old || last!=f.rpm;
    const HesFanReadout readout{sec+1,f.target,f.bestRpm,unsigned(f.fault),f.route,
        f.route?unsigned(chassis.channels[f.route].reason):0u,f.peak,f.rpm,f.duty,mMode,mPct};
    hes_rgb_fan(&readout);
    if(!emit && sec%5!=0)return;
    char row[98];
    if(emit && (f.check.step || f.shutdownErrors)){
        snprintf(row,sizeof row,"MARK DAILY FANCTRL %u %u %u %u %u %u %u",
            unsigned(f.cause),f.check.line,f.check.offset,f.check.step,
            f.check.want,f.check.got,f.shutdownErrors);
        hes_record(row);
    }
    snprintf(row,sizeof row,"MARK DAILY FAN %d %u %u %d %u %u %d",
        f.peak,f.target,f.duty,f.rpm,unsigned(f.fault),chassis.subtype(aux::Lpg),chassis.led);
    if(auto *p=IOService::getPlatform()){
        char value[96];
        snprintf(value,sizeof value,"%u %s",sec,row+sizeof("MARK DAILY FAN ")-1);
        p->setProperty("HESFanSample",value);
        if(f.route || probes){
            const auto &item=chassis.channels[f.route];
            snprintf(value,sizeof value,"%u %u %u %u %u %u",f.route,f.route?item.reason:0u,
                     f.route?item.seenType:0u,f.route?item.seenSub:0u,f.attempts,unsigned(f.retryable));
            p->setProperty("HESFanRoute",value);
            if(emit && f.route){
                char log[100];
                snprintf(log,sizeof log,"MARK DAILY FANROUTE %.72s",value);
                hes_record(log);
            }
        }
    }
    if(emit)hes_record(row);
}
