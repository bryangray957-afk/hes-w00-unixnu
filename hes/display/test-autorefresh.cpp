#include "HesAutoRefresh.h"
#include "HesIdleRefresh.h"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <initializer_list>

using namespace hesdpu::refresh;
enum Fault { Good, Busy, Unstable, Gap, HalfBefore, StuckTE, SlowPanel, Torn,
             BadCounter, BadClock, Ignore, StillHalf, StillHalfA4, LateHalf,
             Stalled, Unknown, Lost, NoRestore, RestoreStalled };
struct Bus {
    Fault fault=Good;
    unsigned value=inherited,writes=0,time=0,steps=0,marker=0;
    unsigned stamp=0xfff00000,frame=0xfffffff0,other=0xfffffff0;
    bool canWrite=true;
    unsigned tick=160000;
    unsigned config() const {return value;}
    unsigned ac() const {return fault==BadCounter?~0u:frame;}
    unsigned a4(){
        if(fault==Torn)stamp+=160000;
        return other;
    }
    uint64_t ns() const {return uint64_t(time)*1000000;}
    void delay(){
        time+=fault==BadClock?100:1;
        if(time%8 || fault==StuckTE)return;
        ++steps;
        stamp+=fault==Gap?320000:fault==SlowPanel?192000:tick;
        if((writes==1 && fault==Stalled) || (writes==2 && fault==RestoreStalled))return;
        bool fast=value==single || fault==HalfBefore;
        if(fault==StillHalf || fault==NoRestore || fault==RestoreStalled ||
           (fault==LateHalf && marker==2))fast=false;
        if(fast || !(steps%2))++frame;
        if((fast && fault!=StillHalfA4) || !(steps%2))++other;
    }
    bool owned() const {
        return canWrite && fault!=Busy && !(fault==Unstable && steps>=13);
    }
    unsigned te() const {return stamp;}
    void record(const char *name,unsigned phase,unsigned,unsigned){
        assert(!strcmp(name,"AUTOCOUNT"));
        assert(phase==3 || phase==marker);
        ++marker;
    }
    void set(unsigned n){
        assert(owned() && writes<2);
        assert((!writes && n==single && value==inherited) ||
               (writes==1 && n==inherited && value==single));
        ++writes;
        if(fault==Ignore || (writes==2 && fault==NoRestore))return;
        value=n;
        if(fault==Unknown)value=0x80000003;
        if(fault==Lost)canWrite=false;
    }
};
struct IdleBus {
    unsigned value=single,acCount=0xfffffffeu,a4Count=0xfffffffcu,t=0xfffc0000u,writes=0;
    bool owner=true,ignore=false;
    unsigned idleConfig=inherited;
    bool owned(){return owner;}
    unsigned config(){return value;}
    unsigned te(){return t;}
    unsigned ac(){return acCount;}
    unsigned a4(){return a4Count;}
    void record(const char *msg,unsigned,unsigned,unsigned){assert(!strcmp(msg,"IDLERATE"));}
    void set(unsigned v){
        assert(owner && ((v==single && value==idleConfig)||(v==idleConfig && value==single)));
        ++writes;
        if(!ignore)value=v;
    }
};
static void checkIdle(){
    // A compositor still updating repeatedly behind a confirmed blank.
    // A wake during a swap must retry the restore once ownership returns.
    {
        IdleBus b;
        Idle i{};
        i.enabled=true;
        for(unsigned t=100;t<=1600;t+=100)i.tick(b,t,t,1,t,false,true);
        assert(i.slow && i.checking && b.value==inherited && b.writes==1);
        b.t+=30*160000u;b.acCount+=15;b.a4Count+=15;
        i.tick(b,1851,1700,1,1800,true,true);
        assert(i.checking && b.writes==1);
        i.tick(b,1852,1800,1,1800,false,true);
        assert(!i.checking && i.slow && i.enabled && i.blank && i.activity==1852);
        b.owner=false;
        i.tick(b,1900,1800,1,1800,true,false);
        assert(i.blank && i.slow && b.writes==1);
        b.owner=true;
        i.tick(b,1912,1800,1,1800,false,false);
        assert(!i.blank && !i.slow && b.writes==2 && b.value==single);
    }
    for(unsigned i=0;i<13;++i){
        IdleBus b;
        Idle idle{};
        idle.tick(b,5,100,9,100,false);
        assert(!idle.slow && !idle.last);
        idle.enabled=true;
        idle.tick(b,10,100,9,100,false);
        idle.tick(b,1509,100,9,100,false);
        idle.tick(b,1510,100,9,100,true);
        idle.tick(b,3009,100,9,100,false);
        assert(!b.writes);
        b.ignore=i==1;
        b.owner=i!=2;
        idle.tick(b,3010,100,9,100,false);
        if(i==1 || i==2){assert(b.value==single && !idle.slow);continue;}
        assert(b.writes==1 && b.value==inherited && idle.checking);
        b.t+=30*160000u;
        b.acCount+=i==3?30:15;
        b.a4Count+=i==4?0:15;
        if(i==5)b.value=0x80000003;
        if(i==6)b.owner=false;
        idle.tick(b,3261,100,9,100,false);
        if(i==5 || i==6){assert(!idle.enabled && b.writes==1);continue;}
        if(i==3 || i==4){assert(!idle.enabled && b.value==single);continue;}
        assert(!idle.checking && idle.slow);
        if(i==7)b.ignore=true;
        if(i>=8 && i<12)idle.tick(b,3300,100+(i==8),9+(i==9),100+(i==10),i==11);
        else idle.wake(b,3300);
        assert(!idle.slow && b.writes==2 && idle.enabled==(i!=7));
        assert(b.value==(i==7?inherited:single));
    }
}
int main(){
    checkIdle();
    {
        Bus b;b.tick=116364;
        assert(probe(b,165)==Confirmed && b.marker==3 && b.value==single);
        Bus mismatch;
        assert(probe(mismatch,165)==Skipped && !mismatch.writes);
        Bus half{StillHalfA4};half.tick=116364;
        assert(probe(half,165)==Restored && half.value==inherited);
        for(bool bad:{false,true}){
            Idle i{};i.enabled=true;i.hz=165;
            IdleBus d;d.idleConfig=0x80000003;
            i.tick(d,1,0,0,0,false);
            i.tick(d,1510,0,0,0,false);
            assert(d.value==d.idleConfig && i.checking);
            d.t+=42*116364u;d.acCount+=14;d.a4Count+=bad?21:14;
            i.tick(d,1765,0,0,0,false);
            assert(i.slow==!bad && i.enabled==!bad && !i.checking);
            i.tick(d,1780,0,1,0,false);
            assert(d.value==single && d.writes==2);
        }
    }
    unsigned cases=0;
    auto test=[&](Fault fault,Result expected,unsigned writes,unsigned config=inherited,unsigned hz=120){
        Bus b{fault};
        b.value=config;
        const auto outcome=probe(b,hz);
        assert(outcome==expected && b.writes==writes && b.time<=720);
        if(!writes)assert(b.value==config);
        if(outcome==Confirmed)assert(b.marker==3 && b.value==single);
        if(outcome==Restored)assert(b.value==inherited);
        ++cases;
    };
    test(Good,Confirmed,1);
    test(Good,AlreadySingle,0,single);
    test(Good,Skipped,0,inherited,60);
    for(unsigned v:{0u,2u,~0u,0x80010002u,0x80000003u})test(Good,Skipped,0,v);
    for(auto f:{Busy,Unstable,Gap,HalfBefore,StuckTE,SlowPanel,Torn,BadCounter,BadClock})
        test(f,Skipped,0);
    test(Ignore,Unchanged,1);
    for(auto f:{StillHalf,StillHalfA4,LateHalf,Stalled})test(f,Restored,2);
    for(auto f:{Unknown,Lost})test(f,Uncertain,1);
    for(auto f:{NoRestore,RestoreStalled})test(f,Uncertain,2);
    printf("HD224 guarded auto-refresh: %u scenarios including wrap, no-write gates, rollback and ownership loss OK\n",cases);
}
