#include "HesAw.h"
#include <cassert>
#include <cstdio>
#include <initializer_list>

using namespace hes::aw;
struct Bus {
    unsigned side=0,armed=0,playing=0,stops=0,step=0,fail=0,pos=0;
    uint8_t reg[256]={},ram[4096]={};
    bool corrupt=false,ignoreGainSelect=false;
    Bus(unsigned i,uint16_t chip):side(i){
        reg[0x57]=chip>>8;
        reg[0x58]=chip&255;
        reg[0x64]=reg[0x67]=0x80;
        reg[0x06]=0x20;
        reg[0x12]=0xf5;
        reg[0x45]=0x20;
        reg[0x46]=0xea;
    }
    void delay(unsigned n){assert(n==550);}
    bool read(uint8_t addr,uint8_t index,uint8_t *data,unsigned len){
        assert(addr==address(side) && len && len<=32);
        if(++step==fail)return false;
        if(index==0x42){
            assert(pos>=0x800 && pos+len<=4096 && (reg[0x45]&4));
            memcpy(data,ram+pos,len);
            if(corrupt && pos==0x800)*data^=1u;
            pos+=len;
        }else memcpy(data,reg+index,len);
        return true;
    }
    bool write(uint8_t addr,uint8_t index,const uint8_t *data,unsigned len){
        assert(addr==address(side) && len && len<=32);
        if(++step==fail)return false;
        if(index==0x42){
            assert(pos>=0x800 && pos+len<=4096 && (reg[0x45]&4));
            memcpy(ram+pos,data,len);pos+=len;
        }else{
            assert((index>=6 && index<=0x4d) || (reg[0x58]==0x80 &&
                   (index==0x5e || (reg[0x5e]==0x7d &&
                    (index==0x56 || index==0x6f || index==0x72 || index==0x77 || index==0x7d)))));
            if(index==0x47)assert(*data==addr);
            memcpy(reg+index,data,len);
            if(index==0x46 && ignoreGainSelect)reg[0x46]&=0xfe;
            if(index==0x40)pos=unsigned(data[0])*256+data[1];
            if(index==9){
                if(*data==1 && (reg[8]&3)==0){
                    assert(++armed==1 && !memcmp(ram+2048,hesAwWave,sizeof hesAwWave));
                    assert(!(reg[6]&32) && reg[7]<=(reg[0x58]==0x80?64:32) && !reg[0x0b] && (reg[0x12]&0xf0)==0);
                    assert(!(reg[0x45]&0x24) && !(reg[0x46]&0x62));
                    assert(reg[0x46]==((reg[0x58]&1)?0x88:0x89));
                    reg[0x3f]=1;playing++;
                }else{
                    assert((reg[0x58]&1u)?*data==2:(*data==1 && (reg[8]&3)==3));
                    reg[0x3f]=0;stops++;
                }
            }
        }
        return true;
    }
};
int main(int argc,char **argv){
    if(argc==2 && !strcmp(argv[1],"--stock")){
        for(unsigned i=0;i<2;i++){
            Bus bus(i,0x9380);Device<Bus> dev{bus,i};
            assert(dev.probe() && dev.start(dev.gain(100)));
            printf("%u",address(i));
            for(unsigned k:{0x46,0x45,0x0a,0x0b,0x12,8,6,0x4c,7,9,0x47,0x18,0x1c,0x21,0x48,0x4a,0x4b,0x4d,0x56,0x5e,0x6f,0x70,0x72,0x77,0x7d})printf(" %u",bus.reg[k]);
            puts("");
        }
        return 0;
    }
    uint32_t next=0,mask=0;
    for(unsigned side:{0u,1u}){
        assert(resetPad(side,0,mask,next) && mask==0x3ff && next==0x200);
        assert(resetPad(side,0x800,mask,next) && mask==0x13ff && next==0x1200);
        assert(resetPad(side,0x82c,mask,next) && next==0x1200);
        for(unsigned bad:{0x2cu,~0u,4u,0x804u})assert(!resetPad(side,bad,mask,next));
    }
    assert(!resetPad(2,0,mask,next));
    assert(serialDiv(1,0,0)==1 && serialDiv(0x609,0,0)==7 && serialDiv(0x10b,0,0)==11);
    assert(serialDiv(0x2601,8,~17u)==10 && !serialDiv(0x2601,8,~18u));
    assert(!serialDiv(~0u,0,0) && !serialDiv(0x301,0,0));
    assert(!pad(~0u,2,next) && !pad(0x200,1,next) && !pad(4,2,next));
    assert(pad(0x800,2,next) && next==0x284b && pad(4,1,next) && next==0x2047);
    for(unsigned first=0;first<2;first++){
        ProbeSet p{};
        assert(!p.wanted(2) && p.wanted(0) && p.wanted(1));
        p.finish(first,false); // reset attempted, success or foreign hardware
        p.finish(first,true);
        assert(!p.wanted(first) && p.attempts[first]==1);
        unsigned other=first^1;
        p.finish(other,true);
        p.finish(other,true);
        assert(p.wanted(other) && p.attempts[other]==2);
        p.finish(other,true);
        assert(!p.remaining && p.attempts[other]==3);
        ProbeSet q{};
        q.finish(other,true);q.finish(other,false);
        assert(!q.wanted(other) && q.wanted(first));
        q.publish(other,true);
        assert(!q.verified(other) && !q.wanted(other));
        q.identify(first);
        for(unsigned i=0;i<3;i++){
            assert(q.due(first) && q.verified(first));
            q.publish(first,false);
            q.identify(first);q.finish(first,false);
        }
        for(unsigned i=0;i<4;i++)assert(!q.due(first));
        assert(q.due(first) && q.attempts[first]==1);
        q.publish(first,true);
        assert(!q.remaining && !q.due(first) && !q.due(other));
    }
    Request r{};
    assert(!r.parse(4,100) && !r.parse(3,101) && !r.parse(0,0));
    assert(r.parse(3,0) && r.event==Event::Stop && r.parse(3,100) && r.level==100);
    unsigned rejects=0;
    for(unsigned i=0;i<2;i++){
        for(uint16_t id: {0x9360u,0x9370u,0x9371u,0x9380u,0x9381u}){
            Bus bus(i,id);Device<Bus> dev{bus,i};
            assert(!dev.start(32) && dev.probe() && !bus.armed);
            assert(dev.limit()==(id==0x9380?64u:32u) && dev.gain(100)==dev.limit() && !dev.gain(101));
            assert(!dev.start(dev.limit()+1) && !dev.start(0) && dev.start(dev.gain(100)));
            const unsigned steps=bus.step;
            uint8_t state=0;
            assert(dev.observe(state) && state==1 && !dev.playing(state));
            for(unsigned n=0;n<16;++n){
                bus.reg[0x3f]=0xf0|n;
                assert(dev.observe(state) && state==n && dev.playing(state)==(n==7));
            }
            bus.reg[0x3f]=7;
            assert(bus.playing==1 && dev.stop() && bus.stops==1);
            for(unsigned n=1;n<=steps;n++){
                Bus faulty(i,id);faulty.fail=n;Device<Bus> test{faulty,i};
                assert(!(test.probe() && test.start(16)) && !faulty.armed && !faulty.reg[0x5e]);
                if(n<=3)assert(test.readFailed());
                rejects++;
            }
            Bus corrupt(i,id);corrupt.corrupt=true;Device<Bus> bad{corrupt,i};
            assert(bad.probe() && !bad.start(32) && !corrupt.armed && !(corrupt.reg[0x45]&4));
            if(!seriesS(id)){
                Bus masked(i,id);masked.ignoreGainSelect=true;Device<Bus> bypass{masked,i};
                assert(bypass.probe() && !bypass.start(32) && !masked.armed);
            }
            Bus no(i,id);no.reg[0x64]=no.reg[0x67]=0;Device<Bus> wrong{no,i};
            assert(!wrong.probe() && !wrong.readFailed() && !wrong.start(32));
        }
        Bus unknown(i,0x9361);Device<Bus> deny{unknown,i};assert(!deny.probe() && !deny.start(16));
    }
    printf("HES dual AW8693x/S: ID, RAM, bypass, gain, one-shot, stop, %u failed transactions OK\n",rejects);
}
