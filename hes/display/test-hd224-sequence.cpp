#include <cassert>
#include <cstdio>
#include <vector>
#define HES_HIDPI 1
#include "HesPanelTiming.h"
#include "HesDpuCadence.h"
#include "HesRates.h"
#include "hd224.h"

struct Bus {
    unsigned reg[256]={}, time=0xffff0000u, step=320000, ms=0, writes=0;
    unsigned busyUntil=0,fail=0, stuck=0, lost=0, transient=0;
    bool offline=false, unchanged=false;
    bool high=false,declineHigh=false,declineBack=false;
    std::vector<unsigned> fifo, sent, payload;
    Bus(){reg[1]=0x1f5;reg[0x3c/4]=0x14000000;reg[0x84/4]=4;reg[0x4c/4]=12;}
    bool open(){return !offline;}
    bool owned(){return !lost || sent.size()<lost;}
    void record(const char*,unsigned,unsigned,unsigned){}
    unsigned stamp(){return time;}
    void sleepMs(){
        ++ms;
        if(busyUntil && ms>=busyUntil)reg[2]=0;
        if(transient && ms>=transient)step=320000;
        if(ms%10==0)time+=step;
    }
    void delayUs(unsigned){}
    unsigned read(unsigned off){return reg[off/4];}
    void write(unsigned off,unsigned value){
        ++writes;
        if(off==0x17c){fifo.push_back(value);return;}
        if(off==0x110){assert(value==1);reg[off/4]=0;return;}
        if(off==0x90){
            assert(value==1 && reg[0x15c/4]==0x30006 && fifo.size()==2);
            if(fifo[0]==0xc0390003u){
                assert(reg[0x4c/4]==8 && !sent.empty() && sent.back()==0x801500feu);
                payload.push_back(fifo[1]);
            }else assert(reg[0x4c/4]==4 && !fifo[1] && (fifo[0]>>16)==0x8015);
            sent.push_back(fifo[0]); fifo.clear();
            if(sent.size()!=fail)reg[0x110/4]=1;
            if(sent.size()==stuck)reg[2]=8;
            if(high){
                if(sent.size()==13 && !declineHigh)step=116364;
                if(sent.size()==28 && !declineBack)step=160000;
                if(sent.size()==41)step=320000;
            }else{
                if(sent.size()==15 && !unchanged)step=160000;
                if(sent.size()==28)step=320000;
            }
            return;
        }
        assert(off==0x4c || off==0x15c || off==0x1ec);
        reg[off/4]=value;
    }
    void check(unsigned n,bool rollback){
        assert(sent.size()==n+(rollback?13:0));
        for(unsigned i=0;i<sent.size();i++)
            assert(sent[i]==((i<n?hd120[i]:hd60[i-n])|0x80000000u));
        if(!stuck)assert(reg[0x4c/4]==12 && !reg[0x15c/4]);
    }
};
int main(){
#ifdef HES_HD224_165
    for(unsigned initial:{320000u,160000u,116364u}){
        Bus b;b.high=true;b.step=initial;
        assert(hd224::selectHigh(b)==165);
        assert(b.sent.size()==(initial==116364?0:13));
        for(unsigned i=0;i<b.sent.size();i++)assert(b.sent[i]==(hd165[i]|0x80000000u));
    }
    for(bool fail:{false,true}){
        Bus b;b.high=true;b.declineHigh=true;b.declineBack=fail;
        assert(hd224::selectHigh(b)==(fail?60u:120u));
        assert(b.sent.size()==(fail?41:28));
        for(unsigned i=0;i<15;i++)assert(b.sent[i+13]==(hd120[i]|0x80000000u));
        if(fail)for(unsigned i=0;i<13;i++)assert(b.sent[i+28]==(hd60[i]|0x80000000u));
    }
    for(unsigned i=1;i<=13;i++){
        Bus b;b.high=true;b.stuck=i;
        assert(hd224::selectHigh(b)==60 && b.sent.size()==i);
        Bus lost;lost.high=true;lost.lost=i;
        assert(hd224::selectHigh(lost)==60 && lost.sent.size()==i);
    }
    Bus wrong;wrong.high=true;wrong.step=103784;
    assert(hd224::selectHigh(wrong)==60 && !wrong.writes);
    using namespace hesdpu;
    TimerSlip slip{};
    for(unsigned k=0;k<3;++k){
        assert(slip.arm(1000000,500,true)==500);
        slip.observe(1700000);
    }
    assert(slip.samples==3 && slip.average==200 && slip.arm(1000000,500,true)==300);
    slip.observe(4000000);
    assert(slip.stalled==1 && slip.average==200 && slip.expected==0);
    assert(slip.arm(1000000,340,true)==180 && slip.arm(1000000,500,false)==500);
    for(unsigned u:{180u,300u,1000u,3800u})assert(slip.arm(1000000,u,true)==u);
    slip.observe(1000100);
    assert(slip.samples==3 && slip.adjusted==2 && !slip.expected);
    slip.average=1900;
    assert(slip.arm(UINT64_MAX-20,700,true)==350 && slip.expected==0);
    LatchPace pace{};
    pace.observe(0xffff0000u,1000000,1000100,165);
    pace.observe(0xffff0000u+116364u,1500000,1500100,165);
    assert(pace.hi && pace.delay(1500200,true,4,165)==3800);
    pace.observe(pace.stamp,6460000,6460100,165);
    assert(pace.delay(6460200,true,4,165)==500);
    pace.observe(pace.stamp+160000,6500000,6500100,165);
    assert(!pace.hi && !timing::matches(160000,165) && !timing::matches(116364,120));
    puts("HD224 165 Hz stock packets, TE wrap, adaptive poll, 120/60 fallback and ownership OK");
#endif
    for(unsigned packet:{1u,2u}){
        Bus b;b.stuck=packet;
        hd224::Pending pending;
        bool issued=false;
        assert(!hd224::brightness(b,100,&issued,&pending,0));
        assert(issued==(packet==2) && pending.bytes==packet*4);
        unsigned writes=b.writes;
        assert(pending.finish(b,20)==hd224::Pending::Waiting && b.writes==writes);
        b.reg[2]=0;
        assert(pending.finish(b,24)==hd224::Pending::Complete);
        if(packet==1)assert(hd224::brightness(b,200,&issued,&pending,24));
        assert(b.sent.size()==2 && pending.dbv==(packet==1?200u:100u));
        assert(!pending.bytes && b.read(0x4c)==12 && !b.read(0x15c));
    }
    {
        Bus b;b.fail=2;
        hd224::Pending pending;
        assert(!hd224::brightness(b,100,nullptr,&pending,0));
        assert(pending.finish(b,479)==hd224::Pending::Waiting);
        assert(pending.finish(b,480)==hd224::Pending::Failed && !pending.bytes);
    }

    for(unsigned dbv:{0u,8u,255u,256u,0x1234u,0x3fffu}){
        Bus b;
        bool issued=false;
        assert(hd224::brightness(b,dbv,&issued) && issued);
        assert(b.sent.size()==2 && b.sent[0]==0x801500feu && b.sent[1]==0xc0390003u);
        assert(b.payload.size()==1 && (b.payload[0]&0xff0000ffu)==0xff000051u);
        assert(((b.payload[0]>>8)&255)==(dbv>>8) && ((b.payload[0]>>16)&255)==(dbv&255));
        assert(b.reg[0x4c/4]==12 && !b.reg[0x15c/4]);
    }
    for(unsigned dbv:{1u,7u,0x4000u,~0u}){
        Bus b;assert(!hd224::brightness(b,dbv) && !b.writes);
    }
    for(unsigned step:{1u,2u}){
        Bus b;b.fail=step;
        bool issued=true;
        assert(!hd224::brightness(b,1024,&issued) && b.sent.size()==step);
        assert(issued==(step==2));
        assert(!b.reg[0x15c/4] && b.reg[0x4c/4]==12);
    }
    Bus lost;lost.lost=1;
    bool issued=true;
    assert(!hd224::brightness(lost,0,&issued) && lost.sent.size()==1 && !issued);
    Bus inUse;inUse.reg[2]=5;
    assert(!hd224::brightness(inUse,1500) && !inUse.writes);
    puts("HD224 DBV byte order, page command, blank, restore and 8 fault paths OK");
    Bus transientBusy;transientBusy.reg[2]=5;transientBusy.busyUntil=55;
    assert(hd224::select(transientBusy)==120);transientBusy.check(15,false);
    Bus blocked;blocked.reg[2]=5;
    assert(hd224::select(blocked)==60 && blocked.writes==0 && blocked.ms<=70);
    Bus normal;
    assert(hd224::select(normal)==120);normal.check(15,false);
    Bus fast;fast.step=160000;assert(hd224::select(fast)==120 && fast.writes==0);
    Bus unchanged;unchanged.unchanged=true;assert(hd224::select(unchanged)==60);unchanged.check(15,true);
    Bus transient;transient.transient=210;assert(hd224::select(transient)==60);transient.check(15,true);
    for(unsigned i=1;i<=15;i++){
        Bus timeout;timeout.fail=i;assert(hd224::select(timeout)==60);timeout.check(i,i>1);
        Bus busy;busy.stuck=i;assert(hd224::select(busy)==60);busy.check(i,false);
        Bus loss;loss.lost=i;loss.unchanged=true;assert(hd224::select(loss)==60);loss.check(i,false);
    }
    for(unsigned i=0;i<7;i++){
        Bus b;
        switch(i){
            case 0:b.offline=true;break;
            case 1:b.reg[2]=8;break;
            case 2:b.reg[0x110/4]=1;break;
            case 3:b.step=0;break;
            case 4:b.step=213333;break;
            case 5:b.reg[1]=0;break;
            case 6:b.reg[0x3c/4]=0;break;
        }
        assert(hd224::select(b)==60 && !b.writes);
    }
    puts("HD224 separate DCS: stable and transient TE, 45 transfer faults, 7 no-write guards OK");
}
