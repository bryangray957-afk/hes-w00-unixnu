#include "HesFan.h"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <initializer_list>
using namespace hes::chassis;
struct Port {
    uint8_t regs[Count][128]{};
    bool good[Count]={true,true,true,true,true};
    uint8_t sub=12,tachSub=0x15;
    unsigned operations=0,fail=0,writes=0,pairs=0,reads=0,rotations=0;
    bool stuck=false,tracing=false;
    uint8_t ctrlZero=0,ctrlOne=0,dutyCorrupt=0;
    int measured=7200;
    bool ok(Line pin){return good[pin] && ++operations!=fail;}
    bool transient=true;
    bool identify(Line pin){return ok(pin);}
    bool mayRetry(Line pin)const{assert(pin<Count);return transient;}
    unsigned subtype(Line line){assert(line==Lpg || line==Tach);return line==Lpg?sub:tachSub;}
    bool read(Line line,unsigned off,uint8_t &v){
        ++reads;
        if(!ok(line))return false;
        v=regs[line][off];
        return true;
    }
    bool write(Line line,unsigned off,uint8_t v){
        assert(writable(line,off));
        if(!ok(line))return false;
        if(tracing)printf(" %u=%u",off,v);
        if(line==Power && v==128 && off==0x44){
            assert(regs[Signal][0x44]==130 && (regs[Lpg][0x46]&(sub==11?0xdb:0xff))==(sub==11?0x80:0xa4));
            assert((regs[Tach][0x40]&3)==0 && (regs[Tach][0x46]&128));
        }
        if(line==Lamp)assert(off!=0x44 || (v&0x8f)==128);
        if(line==Tach){
            if(off==0x40)assert(!(v&3));
            if(off==0x44 || off==0x46)assert(!(regs[Tach][0x40]&3));
        }
        ++writes;
        if(!stuck)regs[line][off]=v;
        if(line==Lpg && off==0x46)regs[line][off]=(regs[line][off]&~ctrlZero)|ctrlOne;
        return true;
    }
    bool pair(unsigned v){
        assert(v>0 && v<=(sub==12?1023u:63u));
        if(!ok(Lpg))return false;
        if(tracing)printf(" 68=%u",v);
        regs[Lpg][0x44]=uint8_t(v^dutyCorrupt);
        regs[Lpg][0x45]=uint8_t(v>>8);
        ++pairs;
        return true;
    }
    int measure(bool requireStill=false){
        if(requireStill)assert(!regs[Power][0x44] && regs[Signal][0x44]==2 && !(regs[Lpg][0x46]&128));
        else assert(regs[Power][0x44]==128 && regs[Signal][0x44]==130 && (regs[Lpg][0x46]&(sub==11?0xdb:0xff))==(sub==11?0x80:0xa4));
        ++rotations;
        return measured;
    }
};
static void closedLoop(){
    for(unsigned sub:{2u,11u,12u,17u})for(unsigned rpm:{7000u,9800u,12400u})
    for(int direction:{-1,1}){
        Port p;Fan f;p.sub=sub;
        if(sub==11)p.ctrlZero=0x24;
        const unsigned sample=rpm==7000?561:rpm==9800?661:781;
        unsigned sec=0;
        auto step=[&](){++sec;f.tick(p,sec,(sec<<12)|sample);};
        while(sec<3 && !f.on)step();
        assert(f.on && f.target==rpm && !f.trim && f.duty==stockPWM(rpm));
        const auto drive=[&](){return p.regs[Lpg][0x44]|(unsigned(p.regs[Lpg][0x45])<<8);};
        const unsigned initial=drive();
        auto sampleRpm=[&](int measured){
            p.measured=measured;
            const unsigned due=f.next, before=p.rotations;
            assert(due>sec && due-sec<=6);
            while(sec<due)step();
            assert(f.on && f.fault==Good && p.rotations==before+1);
            assert(p.regs[Signal][0x44]==0x82 && p.regs[Power][0x44]==0x80);
            assert(drive()==plan(sub,f.duty).value);
        };
        sampleRpm(int(rpm)+direction*int(margin));
        assert(!f.trim && drive()==initial);
        for(int n=1;n<=8;++n){
            sampleRpm(int(rpm)-direction*(int(margin)+1));
            assert(f.trim==direction*(n<6?n*2:12));
            assert(direction>0 ? drive()>initial : drive()<initial);
        }
        for(int n=0;n<6;++n)sampleRpm(int(rpm)+direction*(int(margin)+1));
        assert(!f.trim && drive()==initial);
    }
    puts("HES fan: all 24 PWM subtype, thermal target and regulation direction cases OK");
}
static void trace(){
    constexpr unsigned kinds[]={2,11,12,17};
    for(unsigned sub:kinds)for(unsigned pct=0;pct<=100;++pct){
        if(pct && pct<20)continue;
        Port p;
        p.tracing=true;p.sub=sub;
        printf("%u %u",sub,pct);
        assert(pulse(p,pct));
        puts("");
    }
}
static void tach(){
    unsigned n=0;
    for(unsigned rpm=5300;rpm<=13000;rpm+=50){
        for(unsigned offset=0;offset<220;offset+=11){
            Capture s;
            for(unsigned us=1;us<=Capture::length+220;us+=220)
                if(!s.add(us,(uint64_t(us+offset)*rpm/15000000)&1))break;
            int diff=s.rpm(true)-int(rpm);
            assert(diff<325 && diff>-325);
            ++n;
        }
    }
    Capture s;
    s.add(41,false);assert(s.add(1600,true) && s.rpm(true)==-1);
    unsigned recoveries=0;
    for(unsigned speed=5800;speed<=13000;speed+=100){
        for(unsigned start=500;start<18000;start+=500){
            Capture timed;
            for(unsigned us=0;us<=Capture::length;us+=220){
                if(us>=start && us-start<1500)continue;
                if(!timed.add(us,(uint64_t(us)*speed/15000000)&1))break;
            }
            const int actual=timed.rpm(true);
            assert(actual>=int(speed)-500 && actual<=int(speed)+500);
            if(timed.broken)++recoveries;
        }
    }
    assert(recoveries>=1800);
    printf("%u windows with delayed scheduling, ",recoveries);
    // A sequence of short fragments proves neither rotation nor a stall.
    s={};for(unsigned i=0;i<28;++i)assert(s.add(i*1000,i&1));
    assert(s.rpm(true)==-1);
    s={};assert(s.add(0,false) && s.add(200,true) && s.add(400,false));
    assert(!s.add(600,true) && s.rpm(true)==-1);
    s={};s.add(41,true);assert(!s.add(39,true) && s.rpm(true)==-1);
    s={};assert(s.rpm(false)==-1 && s.rpm(true)==-1);
    for(unsigned us=0;us<=Capture::length;us+=220)s.add(us,false);
    assert(s.rpm(true)==0);s.missed=true;assert(s.rpm(true)==tachBusy);
    // One lost SPMI guard at every possible sample position. Keep valid
    // pulse intervals but never claim a stopped fan across that hole.
    for(unsigned hole=0;hole<=Capture::length;hole+=220){
        for(unsigned speed:{0u,7000u,12400u}){
            Capture timed;
            for(unsigned us=0;us<=Capture::length;us+=220){
                if(us==hole){timed.missed=true;continue;}
                if(!timed.add(us,(uint64_t(us)*speed/15000000)&1))break;
            }
            int v=timed.rpm(true);
            if(!speed)assert(v==tachBusy);
            else assert(v>int(speed)-600 && v<int(speed)+600);
        }
    }
    printf("%u tach timings, ",n);
}
int main(int argc,char **argv){
    if(argc==2 && !strcmp(argv[1],"--stock")){trace();return 0;}
    if(argc==2 && !strcmp(argv[1],"--owners")){
        for(unsigned base:{0u,2048u})for(unsigned bits=0;bits<512;bits++){
            ApidSelection route;
            for(unsigned i=0;i<3;i++)route.consider(base+5+11*i,(bits>>(3*i))|0xc0);
            printf("%u %u %u\n",base,bits,route.apid);
        }
        return 0;
    }
    closedLoop();
    static_assert(ppid[Power]!=ppid[Lamp] && bus(Power)!=bus(Lamp));
    assert(!identity(Lamp,0x13,12) && !identity(Lpg,0x10,0x11));
    assert(!identity(Lpg,0x13,0) && !identity(Count,16,0x13));
    for(unsigned k=0;k<256;k++)for(unsigned l=0;l<Count;++l)
        assert(!writable(Line(l),k) || (k>=0x40 && k<=0x47));
    for(unsigned n=0;n<=20000;n++){
        unsigned val=stockPWM(n);
        assert((!n && !val) || (n && val>=20 && val<=100));
        if(n)assert(val>=stockPWM(n-1));
    }
    Port p;
    assert(light(p)==2 && !p.regs[Power][0x44]);
    const unsigned count=p.writes;
    assert(light(p)==1 && p.writes==count);
    p.regs[Lamp][0x44]|=2;
    assert(light(p)==-2 && p.writes==count);
    p={};p.stuck=true;assert(light(p)==-3);
    p={};p.good[Lamp]=false;assert(light(p)==-1 && !p.writes);
    {
        LampPower lp{};
        assert(lp.sample(p,0) && lp.result==-1 && !p.writes);
        p.good[Lamp]=true;
        assert(!lp.sample(p,0) && lp.sample(p,1) && lp.done && lp.result==2);
        const unsigned done=p.operations;
        assert(!lp.sample(p,100) && done==p.operations);
        p={};p.stuck=true;lp={};
        assert(lp.sample(p,0) && lp.readOnly && lp.result==-3);
        const unsigned attempted=p.writes;
        p.stuck=false;
        assert(lp.sample(p,1) && p.writes==attempted);
        p={};lp={};p.good[Lamp]=false;p.transient=false;
        assert(lp.sample(p,0) && lp.done && !lp.sample(p,60) && !p.writes);
    }
    {
        Fan pwm;
        p={};p.sub=11;p.ctrlZero=0x20;
        pwm.tick(p,1,740);assert(pwm.on && p.regs[Lpg][0x46]==0x84);
        pwm.tick(p,2,741);assert(pwm.bestRpm==7200);
        pwm.stop(p,Good);assert(pwm.fault==Good && !pwm.shutdownErrors && !p.regs[Power][0x44]);
        for(unsigned zero:{0u,4u,0x20u,0x24u}){
            p={};p.sub=11;p.ctrlZero=zero;
            pwm={};pwm.tick(p,1,740);
            assert(pwm.on && pwm.fault==Good && p.regs[Lpg][0x46]==(0xa4&~zero));
            pwm.tick(p,2,741);assert(pwm.bestRpm==7200);
            pwm.stop(p,Good);assert(!pwm.shutdownErrors && pwm.fault==Good && !p.regs[Power][0x44]);
        }
        p={};p.sub=11;p.ctrlZero=0x24;p.dutyCorrupt=1;
        pwm={};pwm.tick(p,1,740);
        assert(!pwm.on && pwm.cause==Write && pwm.check.offset==0x44 && pwm.check.step==4);
        assert(!pwm.shutdownErrors && !(p.regs[Power][0x44]&128));
        for(unsigned zero:{0x80u,4u,0x20u}){
            p={};p.sub=zero==0x80?11:12;p.ctrlZero=zero;
            pwm={};pwm.tick(p,1,740);
            assert(!pwm.on && pwm.cause==Write && pwm.check.step==4);
            assert(pwm.check.line==Lpg && pwm.check.offset==0x46 && pwm.check.want==0xa4);
            assert(!(p.regs[Power][0x44]&128));
            if(zero==0x80)assert(pwm.fault==Write && !pwm.shutdownErrors);
            else assert(pwm.fault==LostControl && pwm.shutdownErrors==4);
        }
        p={};p.sub=11;p.ctrlOne=2;
        pwm={};pwm.tick(p,1,740);
        assert(!pwm.on && pwm.check.got==0xa6 && pwm.fault==LostControl && pwm.cause==Write);
    }
    for(unsigned l=Power;l<Count;++l){
        p={};p.good[l]=false;
        Fan f;f.tick(p,1,780);
        assert(f.fault==Route && !p.writes && !p.pairs);
        assert(f.route==l && f.attempts==1 && f.retryable);
        p.good[l]=true;
        f.tick(p,3,790);assert(!f.on && !p.writes);
        f.tick(p,4,420);assert(!f.on && !p.writes && f.fault==Route);
        f.tick(p,6,785);assert(f.on && p.writes && !f.route && f.fault==Good && !f.attempts);
        p={};p.good[l]=false;
        Fan permanent;
        for(unsigned sec=1;sec<=90;sec++)permanent.tick(p,sec,780+(sec<<12));
        assert(permanent.attempts==4 && !p.writes && !permanent.retryable);
        p.good[l]=true;
        permanent.tick(p,100,790);assert(!p.writes && !permanent.on);
        p={};p.good[l]=false;p.transient=false;
        Fan conflict;
        conflict.tick(p,1,780);p.good[l]=true;
        conflict.tick(p,100,781);assert(!p.writes && !conflict.retryable && conflict.attempts==1);
    }
    // .117 has a second unused paired preset on the FG input. Never
    // mistake a real output or an unknown alternate source for this input.
    for(unsigned mode=0;mode<4;mode++)for(unsigned sel=0;sel<16;sel++){
        for(unsigned sub:{0x11u,0x15u}){
            p={};p.tachSub=sub;p.sub=11;
            p.regs[Tach][0x46]=128;p.regs[Tach][0x40]=mode;p.regs[Tach][0x44]=sel;
            Fan f;f.tick(p,1,780);
            if(!mode && (sel==0 || (sub==0x15 && sel==1))){
                assert(f.on && p.regs[Tach][0x44]==0 && p.regs[Tach][0x41]==1);
                f.tick(p,2,781);assert(f.bestRpm==7200);
            }else assert(f.fault==Busy && f.route==Tach && !p.writes && !p.pairs);
        }
    }
    for(int mode=0;mode<4;mode++){
        p={};
        if(mode==0)p.regs[Lpg][0x46]=128;
        else if(mode==1){p.regs[Power][0x46]=128;p.regs[Power][0x40]=1;p.regs[Power][0x44]=128;}
        else if(mode==2){p.regs[Signal][0x46]=128;p.regs[Signal][0x44]=3;}
        else {p.regs[Tach][0x46]=128;p.regs[Tach][0x40]=1;}
        Fan f;f.tick(p,1,780);
        assert(f.fault==Busy && !p.writes && !p.pairs);
        p={};f.tick(p,30,787);assert(!p.writes && f.fault==Busy && !f.retryable);
    }
    Fan f;
    p={};
    unsigned i=0;
    auto at=[&](unsigned t){++i;f.tick(p,i,(i<<12)|(t+1));};
    for(unsigned n=0;n<90;n++)at(500);
    assert(!p.operations && !f.on);
    at(560);at(560);assert(!f.duty);at(560);
    assert(f.on && f.target==7000 && p.pairs==2 && !p.rotations && f.rpm==-1);
    const unsigned limit=p.operations;
    assert(p.regs[Power][0x44]==0x80 && !p.regs[Lamp][0x46]);
    at(552);assert(f.rpm==7200 && f.bestRpm==7200 && p.rotations==1 && p.pairs==2);
    at(660);assert(f.target==9800);
    at(780);assert(f.target==12400);
    p.measured=12600;at(740);assert(f.target==12400);
    for(int j=0;j<11;j++)at(420);
    assert(f.on);at(420);assert(!f.on && f.fault==Good);
    assert(!p.regs[Power][0x44] && p.regs[Lpg][0x46]==0x24);
    at(800);assert(f.on);
    for(int j=0;j<3;j++)f.tick(p,i+j+1,f.prior);
    assert(!f.on && f.fault==Stale);
    at(460);assert(!f.on && f.fault==Good);
    // A transient I/O failure must never leave the fan energized during attach.
    for(unsigned idx=1;idx<=limit;idx++){
        f={};p={};p.fail=idx;
        at(780);
        assert(f.fault!=Good && !f.on && !p.regs[Power][0x44]);
        assert(!(p.regs[Lpg][0x46]&128) && !p.regs[Lamp][0x44]);
    }
    for(int mode=0;mode<3;++mode){
        p={};f={};p.measured=mode==0?0:mode==1?14000:-1;
        at(700);at(710);at(712);
        if(mode==0){
            assert(f.on && !f.bad);
            at(755);assert(f.on && !f.bad);
            at(650);assert(f.on && f.bad==1);
            at(655);
        }
        assert(!f.on && !f.bestRpm && f.fault==(mode==0?Stopped:mode==1?Overspeed:Feedback));
        assert(!p.regs[Power][0x44]);
        at(700);assert(!f.on);
    }
    p={};f={};at(700);p.measured=0;at(700);at(700);
    p.measured=7200;at(700);assert(f.on && f.spinning && !f.bad);
    // Try-lock contention is neither zero RPM nor a real read error.
    p={};f={};at(700);p.measured=tachBusy;at(700);
    assert(f.on && !f.bad && f.contention==1 && f.rpm==-1);
    p.measured=7800;at(700);assert(f.on && !f.contention && f.bestRpm==7800);
    for(unsigned round=0;round<3;round++){
        p.measured=tachBusy;
        for(unsigned tick=0;tick<8 && f.on;tick++)at(700);
        assert(!f.on && !f.owns && !p.regs[Power][0x44] && !(p.regs[Lpg][0x46]&128));
        assert(f.fault==Feedback && f.paused==(round<2));
        p.measured=7200;for(int j=0;j<6;j++)at(700);
        assert(!f.on); // still spinning
        p.measured=0;for(int j=0;j<6 && !f.on;j++)at(700);
        assert(f.on==(round<2));
    }
    p={};f={};at(700);p.measured=tachBusy;at(700);p.stuck=true;at(700);
    assert(f.fault==LostControl && !f.paused);
    p={};f={};at(700);p.measured=16000;at(700);p.measured=tachBusy;at(700);
    assert(!f.on && !f.paused);
    tach();
    printf("%u fan start faults, hysteresis, stale TSENS, output ownership and independent GPIO11s OK\n",limit);
}
