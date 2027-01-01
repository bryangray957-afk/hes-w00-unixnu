// Host replay for stock HD224 runtime DFPS: six DCS profiles, TE watch,
// quiet/active promotion, timeout fallback, busy protection and stop().
#include <cassert>
#include <cstdio>
#include <vector>
#define HES_HIDPI 1
#include "HesRates.h"
#include "hd224.h"
#include "HesDfps.h"
#include "HesRateControl.h"
#include "HesPanelTiming.h"

struct Bus {
    unsigned reg[256]={}, time=0xffff0000u, step=320000, rate=60, packets=0;
    bool allow=true, wrongStep=false;
    unsigned blockAfter=0,postpone=0,lostDone=0,delay=0,triggers=0;
    std::vector<unsigned> fifo,payload;
    Bus(){reg[1]=0x1f5;reg[0x3c/4]=0x14000000;reg[0x84/4]=4;reg[0x4c/4]=12;}
    bool owned(){return allow;}
    void record(const char*,unsigned,unsigned,unsigned){}
    unsigned stamp(){return time;}
    void sleepMs(){if(++packets%10==0)time+=step;}
    unsigned clearBusy=0,doneAt=0,readsBusy=0,loseAt=0;
    unsigned busyTime=0,doneTime=0;
    void delayUs(unsigned n){
        delay+=n;
        if(loseAt && delay>=loseAt)allow=false;
        if(doneAt && delay>=doneAt){reg[0x110/4]=1;doneAt=0;}
        if(clearBusy && delay>=clearBusy)reg[2]=0;
    }
    unsigned read(unsigned off){
        if(off==0x110 && (reg[2]&31))++readsBusy;
        return reg[off/4];
    }
    void write(unsigned off,unsigned value){
        assert(allow && !(reg[2]&31));
        if(off==0x17c){fifo.push_back(value);return;}
        if(off==0x110){reg[off/4]=0;return;}
        if(off==0x90){
            assert(reg[0x15c/4]==0x30006 && value==1 && fifo.size()==2 && fifo.back()==0);
            payload.push_back(fifo[0]);
            fifo.clear();
            ++triggers;
            if(lostDone!=triggers)reg[0x110/4]=1;
            if(postpone==triggers)reg[2]=5;
            if(busyTime){reg[2]=5;clearBusy=delay+busyTime;}
            if(doneTime){reg[0x110/4]=0;doneAt=delay+doneTime;}
            const unsigned n=unsigned(payload.size());
            if(n!=13 && n!=15)return;
            unsigned found=0;
            auto match=[&](auto &cmd){
                if(sizeof(cmd)/sizeof(cmd[0])!=n)return false;
                for(unsigned i=0;i<n;i++)if(payload[i]!=(cmd[i]|0x80000000u))return false;
                return true;
            };
            if(match(hd60))found=60;
            else if(match(hd90))found=90;
            else if(match(hd120))found=120;
            else if(match(hd165))found=165;
            else if(match(hd185))found=185;
            else if(match(hd240))found=240;
            if(!found && n==13 && payload[2]==(hd90[2]|0x80000000u))return;
            assert(found && "DCS packets must match a stock timing profile");
            rate=found;
            step=hd224::ticksFor(found);
            packets++;
            payload.clear();
            return;
        }
        assert(off==0x4c || off==0x15c || off==0x1ec);
        reg[off/4]=value;
        if(off==0x4c && value==12 && triggers==blockAfter)reg[2]=5;
    }
    void te(){time+=wrongStep?160000u:step;}
};

int main(){
    // Stock six-profile geometry and non-blocking TE watch.
    assert(hd224::expectedPackets(60)==13 && hd224::expectedPackets(90)==15 &&
           hd224::expectedPackets(120)==15 && hd224::expectedPackets(165)==13 &&
           hd224::expectedPackets(185)==13 && hd224::expectedPackets(240)==13);
    assert(hd224::expectedPackets(0)==0 && hd224::expectedPackets(75)==0);
    const unsigned rates[]={60,90,120,165,185,240};
    for(unsigned hz:rates){
        hd224::RateWatch w;
        w.reset(hz);
        for(unsigned i=0;i<=5;i++)w.observe(1000000u+i*hd224::ticksFor(hz),hz);
        assert(w.hz==hz);
        hd224::RateWatch bad;
        bad.reset(hz);
        const unsigned wrong=hz==120?320000u:160000u;
        for(unsigned i=0;i<8;i++)bad.observe(1000000u+i*wrong,hz);
        assert(bad.hz==0);
        hd224::RateWatch gap;
        const unsigned step=hd224::ticksFor(hz);
        for(unsigned i=0;i<=5;i++)gap.observe(step*i,hz);
        gap.observe(step*8,hz);
        assert(gap.matched==5);
        for(unsigned i=9;i<=13;i++)gap.observe(step*i,hz);
        assert(gap.matched==10 && gap.hz==hz);
    }
    auto rec=[](const char*,unsigned,unsigned,unsigned){};
    unsigned applied=0;
    auto apply=[&](unsigned hz){applied=hz;};
    for(unsigned from:rates)for(unsigned to:rates){
        using namespace hesdpu;
        assert(timing::ticks(to)==hd224::ticksFor(to) && timing::matches(hd224::ticksFor(to),to));
        assert(timing::period(to)==(1000000000ull+to/2)/to);
        dfps::Runner<Bus,decltype(rec),decltype(apply)> trial{};
        Bus link;
        trial.enable(165);link.step=hd224::ticksFor(165);link.rate=applied=165;
        HesRateControl control{};
        assert(!control.post(from));
        uint64_t ms=100;
        auto tick=[&](bool quiet,bool dark){
            control.update(ms,dark,trial);
            trial.tick(link,ms,quiet,rec,apply,control.mode,dark,control.saved);
            control.update(ms,dark,trial);
            link.te();ms+=5;
        };
        auto select=[&](unsigned hz){
            assert(control.post(hz));
            for(unsigned k=0;k<16;k++)tick(k&1,false);
            assert(link.rate==hz && trial.confirmed() && trial.current==hz && applied==hz);
            assert(hes_rate_actual(control.status())==hz && hes_rate_mode(control.status())==hz);
            if(hes_rate_state(control.status())==HesRateTrial){
                assert(hz>165 && hes_rate_seconds(control.status())==12);
                assert(!control.keep(control.ticket-1));
                assert(control.keep(control.ticket));tick(true,false);
            }
            assert(hes_rate_state(control.status())==HesRateReady);
        };
        tick(false,false);
        assert(!control.post(255) && !control.post(256+60) && !control.post(0x10000003cull));
        select(from);select(to);
        for(unsigned k=0;k<16;k++)tick(true,true);
        assert(trial.current==60 && control.mode==to);
        for(unsigned k=0;k<16;k++)tick(true,false);
        assert(trial.current==to);
        assert(control.post(0));
        for(unsigned k=0;k<16;k++)tick(true,false);
        assert(trial.current==60);
        for(unsigned k=0;k<16;k++)tick(false,false);
        assert(trial.current==165 && !control.mode && link.payload.empty());
        assert(control.post(240));
        for(unsigned k=0;k<16;k++)tick(false,false);
        assert(hes_rate_state(control.status())==HesRateTrial);
        const unsigned stale=control.ticket;
        ms+=11000;tick(false,false);
        assert(!control.post(240) && !control.post(185));
        ms+=2000;
        for(unsigned k=0;k<16;k++)tick(false,false);
        assert(!control.keep(stale) && !control.mode && trial.current==165);
        assert(hes_rate_state(control.status())==HesRateReverted);
        assert(control.post(185));tick(false,false);assert(!control.keep(stale));
        assert(control.post(90)); // changed during verification
        for(unsigned k=0;k<32;k++)tick(true,false);
        assert(trial.current==90 && control.mode==90 && !control.trial);
        assert(control.post(240));link.wrongStep=true;
        for(unsigned k=0;k<304;k++)tick(false,false);
        link.wrongStep=false;
        for(unsigned k=0;k<20;k++)tick(false,false);
        assert(control.mode==90 && trial.current==90 && trial.confirmed() && control.reverted);
    }
    // Losing TE on the way back from a preview must not reinstate it,
    // even if the last confirmed physical rate is 240. Repeat with a
    // partial train that lost the fourth completion and needed cleanup.
    for(unsigned previous:{0u,90u,185u})for(bool lost:{false,true}){
        hesdpu::dfps::Runner<Bus,decltype(rec),decltype(apply)> trial{};
        Bus link;
        trial.enable(165);trial.current=link.rate=applied=240;
        link.step=hd224::ticksFor(240);
        if(lost)link.lostDone=4;
        const auto safe=previous?previous:165u;
        const auto tick=[&](unsigned ms){
            trial.tick(link,ms,false,rec,apply,previous,false,previous);
        };
        tick(1000);
        if(lost){
            tick(1490);
            assert(trial.restoreNeeded && link.payload.back()==0x801500feu);
            link.payload.clear(); // completed page close discards the partial train
            tick(1500);
        }else tick(2550);
        assert(trial.phase==hesdpu::dfps::Restoring && trial.target==safe && link.rate==safe);
        for(unsigned i=0;i<11;i++){link.te();tick(2560+10*i);}
        assert(applied==safe && trial.current==safe && trial.confirmed());
    }
    // DMA completion and MDP ownership can change independently.
    // An after-latch callback and a timer may run within the same ms.
    for(unsigned ready:{0u,1u,2u}){
        hesdpu::dfps::Runner<Bus,decltype(rec),decltype(apply)> trial{};
        Bus link;trial.enable(165);
        link.postpone=1;
        if(ready==1)link.lostDone=1;
        if(ready==2)link.loseAt=4;
        for(unsigned k=0;k<8;k++)trial.tick(link,100,true,rec,apply);
        assert(trial.ownsPage() && link.triggers==1 && !trial.changes);
        assert(link.readsBusy && link.delay<=(ready==0?8u:ready==1?96u:4u));
        link.loseAt=0;link.allow=true;link.reg[2]=0;link.reg[0x110/4]=1;
        trial.tick(link,101,true,rec,apply);
        assert(link.triggers==13 && !trial.ownsPage() && link.rate==60);
    }
    for(unsigned busy:{2u,4u,6u})for(unsigned done:{2u,4u,6u}){
        hesdpu::dfps::Runner<Bus,decltype(rec),decltype(apply)> trial{};
        Bus link;trial.enable(165);
        link.busyTime=busy;link.doneTime=done;
        trial.tick(link,100,true,rec,apply);
        assert(link.triggers==13 && !trial.ownsPage() && link.rate==60);
        assert(link.delay==13u*(1+(busy>done?busy:done)));
    }
    puts("HES DFPS: shared 96 us cap, DMA done with busy MDP <=8 us, owner loss and nine transfer timings OK");
    // Replay M0JBft: status 0x5 either just before the next trigger or
    // immediately after the previous trigger. No duplicate payload, no
    // FIFO reset while owned by scanout and no early rate publication.
    for(unsigned stall=1;stall<=13;++stall)for(bool afterTrigger:{false,true}){
        hesdpu::dfps::Runner<Bus,decltype(rec),decltype(apply)> trial{};
        Bus link;
        trial.enable(165);applied=165;
        (afterTrigger?link.postpone:link.blockAfter)=stall;
        assert(trial.tick(link,2000,true,rec,apply));
        assert(link.triggers==stall && trial.busy() && trial.current==165);
        assert(trial.ownsPage()==(stall<13 || afterTrigger));
        for(unsigned i=0;i<6;i++)trial.tick(link,2001+i,true,rec,apply);
        assert(link.triggers==stall && link.delay<=109 && trial.changes==0);
        link.allow=false;link.reg[2]=0;
        trial.tick(link,2010,true,rec,apply);
        assert(link.triggers==stall && applied==165);
        link.allow=true;trial.tick(link,2011,true,rec,apply);
        assert(link.triggers==13 && !trial.ownsPage() && trial.current==165 && link.rate==60);
        for(unsigned i=0;i<=10;i++){link.te();trial.tick(link,2020+i*17,true,rec,apply);}
        assert(trial.changes==1 && applied==60);
        link.postpone=13+stall;
        assert(trial.tick(link,2300,false,rec,apply) && trial.ownsPage());
        link.reg[2]=0;trial.tick(link,2301,false,rec,apply);
        assert(!trial.ownsPage() && link.triggers==26 && link.rate==165);
        for(unsigned i=0;i<=10;i++){link.te();trial.tick(link,2302+i*6,false,rec,apply);}
        assert(trial.changes==2 && applied==165);
    }
    {
        hesdpu::dfps::Runner<Bus,decltype(rec),decltype(apply)> trial{};
        Bus link;
        trial.enable(165);link.lostDone=4;
        trial.tick(link,6000,true,rec,apply);
        assert(trial.ownsPage() && link.delay<=109 && link.triggers==4);
        trial.tick(link,6482,true,rec,apply);
        assert(!trial.ownsPage() && trial.phase==hesdpu::dfps::Backoff);
        assert(link.triggers==5 && link.payload.back()==0x801500feu && trial.current==165 && !trial.changes);
    }
    {
        hesdpu::dfps::Runner<Bus,decltype(rec),decltype(apply)> trial{};
        Bus link;
        trial.enable(165);link.postpone=1;link.clearBusy=6;
        trial.tick(link,60,true,rec,apply);
        assert(!trial.ownsPage() && link.triggers==13 && link.delay<=19);
    }
    for(unsigned delayed=0;delayed<2;++delayed){
        hesdpu::dfps::Runner<Bus,decltype(rec),decltype(apply)> trial{};
        Bus link;
        trial.enable(165);
        (delayed?link.postpone:link.blockAfter)=2;
        trial.tick(link,50,true,rec,apply);
        trial.stop(link,rec,51);
        assert(trial.ownsPage());
        trial.enable(165);
        assert(trial.ownsPage());
        link.reg[2]=0;link.postpone=3;
        trial.tick(link,53,false,rec,apply);
        assert(trial.ownsPage() && link.triggers==3 && link.payload.back()==0x801500feu);
        link.reg[2]=0;
        trial.tick(link,54,false,rec,apply);
        assert(!trial.busy() && link.triggers==3);
    }
    applied=0;
    hesdpu::dfps::Runner<Bus,decltype(rec),decltype(apply)> r{};
    r.enable(165);
    assert(r.current==165 && !r.busy());
    Bus bus;
    // Activity never triggers a switch.
    assert(!r.tick(bus,1000,false,rec,apply) && bus.packets==0);
    // Quiet requests the stock 60 Hz profile via 13 LP DCS packets.
    const bool started=r.tick(bus,1000+1600,true,rec,apply);
    assert(started);
    assert(bus.rate==60);
    assert(r.busy());
    for(unsigned i=0;i<=10;i++){
        bus.te();
        r.tick(bus,2700+i*20,true,rec,apply);
    }
    assert(r.current==60 && applied==60 && r.changes==1 && !r.busy());
    // Activity restores the startup-confirmed 165 Hz profile.
    assert(r.tick(bus,3000,false,rec,apply) && bus.rate==165 && r.busy());
    for(unsigned i=0;i<=10;i++){
        bus.te();
        r.tick(bus,3000+i*20,false,rec,apply);
    }
    assert(r.current==165 && applied==165 && r.changes==2 && !r.busy());
    // Timeout with a wrong TE cadence restores the previous rate.
    assert(r.tick(bus,5000,true,rec,apply) && bus.rate==60 && r.busy());
    bus.wrongStep=true;
    for(unsigned i=0;i<100 && r.busy() && r.phase==hesdpu::dfps::Switching;i++){
        bus.te();
        r.tick(bus,5000+i*20,true,rec,apply);
    }
    assert(r.failures==1 && r.phase==hesdpu::dfps::Restoring && bus.rate==165);
    bus.wrongStep=false;
    uint64_t restoreMs=6800;
    for(unsigned i=0;i<=10 && r.busy();i++){
        bus.te();
        r.tick(bus,restoreMs+i*20,true,rec,apply);
    }
    assert(!r.busy() && r.current==165);
    const auto before=bus.packets;
    // Busy host is never written.
    bus.allow=false;
    assert(!r.tick(bus,9000,true,rec,apply) && bus.packets==before);
    bus.allow=true;
    // stop() restores the high rate when leaving the daily display path.
    assert(r.tick(bus,10000,true,rec,apply) && bus.rate==60);
    for(unsigned i=0;i<=10;i++){bus.te();r.tick(bus,10000+i*20,true,rec,apply);}
    assert(r.current==60);
    r.stop(bus,rec,10300);
    assert(r.current==165 && bus.rate==165);
    // The workloop can sample one TE edge several times. Repeated values
    // are not new edges, and should neither cancel nor confirm a switch.
    assert(r.tick(bus,11000,true,rec,apply));
    for(unsigned i=0;i<10;i++){
        bus.te();
        for(unsigned k=0;k<8;k++)r.tick(bus,11000+i*17+2*k,true,rec,apply);
        assert(r.busy() && r.current==165);
    }
    bus.te();r.tick(bus,11170,true,rec,apply);
    assert(!r.busy() && r.current==60);
    assert(r.tick(bus,11200,false,rec,apply));
    for(unsigned i=0;i<=10;i++){bus.te();r.tick(bus,11201+i*6,false,rec,apply);}
    assert(!r.busy() && r.current==165);
    // Touch between the low-rate request and its confirmation.
    assert(r.tick(bus,13000,true,rec,apply) && bus.rate==60);
    assert(r.tick(bus,13020,false,rec,apply) && bus.rate==165);
    assert(r.phase==hesdpu::dfps::Restoring && r.current==165);
    const unsigned attempts=bus.packets;
    r.tick(bus,14600,false,rec,apply);
    assert(r.phase==hesdpu::dfps::Backoff && !r.busy() && bus.packets==attempts);
    assert(!r.tick(bus,16000,true,rec,apply) && bus.packets==attempts);
    puts("HES stock DFPS six-rate replay OK");
}
