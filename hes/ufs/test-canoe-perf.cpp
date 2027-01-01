#include "canoe_perf.h"
#include <cassert>
#include <cstdio>
using namespace hesufs;
struct Firmware {
    unsigned ram[32]{},level[2]{2,2},writes=0,rings=0;
    bool lost=false,mismatch=false,deny=false;
    Firmware(){ram[1]=1;}
    unsigned read(unsigned off){assert(off<128);return ram[off/4];}
    void write(unsigned off,unsigned v){assert(off<128);ram[off/4]=v;}
    void delay(unsigned){}
    void ring(){
        ++rings;
        assert(!ram[1] && !ram[4] && ((ram[6]>>10)&255)==0x13);
        if(lost)return;
        unsigned msg=ram[6]&255,d=ram[7],start=ram[8],n=0;
        auto r=ram+8;
        ram[1]=1;ram[7]=0;
        if(mismatch)ram[6]^=1u<<18;
        switch(msg){
        case 0:r[0]=4u<<16;n=1;break;
        case 1:r[0]=2;n=1;break;
        case 3:r[0]=0xc0000000u|(d?0:1u<<25);r[1]=100;r[2]=4000000;r[3]=8;n=8;break;
        case 4:
            assert(start==0 || start==4);
            r[0]=4+((4-start)<<16);n=21;
            for(unsigned j=0;j<4;j++){
                unsigned code=start+j+1;
                r[1+j*5]=code;r[4+j*5]=code*500000;r[5+j*5]=code;
            }
            break;
        case 6:r[0]=d?6:8;r[1]=1;n=2;break;
        case 7:if(deny && d==1)ram[7]=~0u;else{level[d]=start;++writes;}break;
        case 8:r[0]=level[d];n=1;break;
        default:assert(false);
        }
        ram[5]=8+n*4;
    }
};
int main(){
    Interaction hint{};
    assert(hint.duration(true,0)==260 && hint.duration(false,55)==220);
    assert(hint.duration(false,54)==180 && !hint.duration(false,24) && !hint.duration(false,101));
    hint.extend(260);hint.extend(220);
    assert(hint.active(259) && !hint.active(260));
    hint.extend(420);
    assert(hint.active(419) && !hint.active(420));
    CanoeGovernor ui;
    Firmware desktop;CanoePerf dvfs;
    assert(dvfs.probe(desktop));
    for(unsigned ms=0;ms<=420;ms+=5){
        unsigned vote=ui.select(0,500,false,true,hint.active(ms));
        assert(vote==unsigned(ms<420));
        assert(dvfs.apply(desktop,vote));
        assert(desktop.writes==(ms<420?2u:4u));
    }
    assert(desktop.level[0]==2 && desktop.level[1]==2);
    assert(!ui.select(90,500,false,true));
    assert(ui.select(0,500,false,true,true));
    assert(!ui.select(0,800,false,true,true));
    assert(!ui.select(0,710,false,false,true));
    assert(ui.select(0,720,false,true,true));
    assert(!ui.select(0,-1,false,true,true));
    assert(!ui.select(0,500,true,true,true));
    puts("HES touch/GPU deadlines, idle restoration, two-domain writes and thermal veto passed");
    CanoeGovernor g;
    for(unsigned n=0;n<=128;n++)assert(!g.select(n,700,false,true));
    assert(g.select(129,700,false,true)==1);
    assert(g.select(64,700,false,true)==1);
    assert(!g.select(63,700,false,true));
    assert(g.select(129,799,false,true)==1);
    assert(!g.select(129,800,false,true));
    assert(!g.select(129,720,false,false));
    assert(!g.select(129,721,false,true));
    assert(g.select(129,720,false,true)==1);
    assert(!g.select(129,-1000,false,true));
    assert(!g.select(129,700,false,false));
    assert(!g.select(200,700,true,true));
    assert(g.khz(1,0)==2496000 && g.khz(1,1)==2668800);
    assert(!g.khz(2,0) && !g.khz(2,1));
    // HyCcrc, ten F1 samples with the previous boot policy in mode 2.
    // Loads are synthetic: F1 does not carry the individual 5 ms counts.
    const int peaks[]={525,737,811,834,818,826,733,745,822,841};
    CanoeGovernor light,busy;
    for(unsigned i=0;i<sizeof(peaks)/sizeof(peaks[0]);++i){
        assert(!light.select(1,peaks[i],false,true));
        assert(busy.select(129,peaks[i],false,true)==unsigned(i<2));
    }
    Firmware io;CanoePerf p;
    assert(p.probe(io));
    // Exercise clamping and restore independently of the load policy.
    for(unsigned i=0;i<2;i++)assert(p.update(io,i,4500000));
    assert(io.level[0]==8 && io.level[1]==6);
    for(unsigned i=0;i<2;i++)assert(p.update(io,i,g.khz(1,i)));
    assert(io.level[0]==4 && io.level[1]==5);
    io.level[1]=3;
    assert(p.update(io,0,0) && p.update(io,1,0));
    assert(io.level[0]==2 && io.level[1]==3 && io.writes==5);
    for(unsigned i=0;i<3;i++){
        Firmware f;CanoePerf q;
        if(i==0)f.lost=true;
        if(i==1)f.mismatch=true;
        if(i==2)f.ram[1]=0;
        assert(!q.probe(f) && !q.probe(f) && f.rings==(i==2?0:1) && !f.writes);
    }
    struct Oversized:Firmware {void ring(){Firmware::ring();ram[5]=108;}};
    Oversized bad;CanoePerf guarded;
    assert(!guarded.probe(bad) && guarded.error==0x200 && !guarded.words);
    Firmware denied;CanoePerf r;denied.deny=true;
    assert(r.probe(denied) && !r.apply(denied,1) && r.error==0x307 && denied.writes==2 && denied.level[0]==2);
    puts("PDP SCMI: both OPP encodings, pagination, limits, restore, hysteresis, thermal guard, denied and lost transfers OK");
}
