#include "HesMotion.h"
#include <cassert>
#include <cmath>
#include <cstdio>
#include <random>

using namespace hes::motion;
#include "qsh-payload.h"
int main(){
    uint8_t wire[384]{};
    std::mt19937 r(0x330);
    for(unsigned i=0;i<40000;i++){
        uint32_t bits=r();float f;
        memcpy(&f,&bits,sizeof f);
        for(unsigned k=0;k<2;k++){
            int32_t n=0;
            bool ok=axis(k,bits,n);
            auto value=double(f)*(k?180000/M_PI:1000/9.80665);
            if(!std::isfinite(value) || fabs(value)>(k?4096001:32001))assert(!ok);
            else if(std::abs(value)<(k?4095999:31999))assert(ok && std::abs(value-n)<=0.51);
        }
    }
    QshSuid sensor{0x11111111111ULL,0x888888888888ULL};
    Payload lookupPb,namePb;
    namePb.id(2,sensor);
    qshpb_put_bytes(&namePb.w,1,(const uint8_t*)"accel",5);
    lookupPb.id(1,lookup);
    lookupPb.event(768,namePb);
    auto len=lookupPb.ind(wire);
    Message found{};
    assert(decode(Accel,wire,len,found) && same(sensor,found.found));
    assert(!decode(Gyro,wire,len,found));
    for(unsigned i=0;i<len;i++)assert(!decode(Accel,wire,i,found));
    Payload p,s,t;
    p.id(1,sensor);
    float first[]={2.0,-3.0,1.0};
    qshpb_put_bytes(&s.w,1,reinterpret_cast<uint8_t *>(first),sizeof first);
    p.event(1025,s);
    for(uint32_t v:{0u,0x3f800000u,0xc11ce80au})qshpb_put_fixed32(&t.w,1,v);
    p.event(1025,t);
    len=p.ind(wire);
    Message report{};
    assert(decode(Accel,wire,len,report) && report.ready && same(report.src,sensor));
    assert(!report.sample.v[0] && report.sample.v[1]==102 && report.sample.v[2]==-1000);
    Payload bad;
    qshpb_put_fixed32(&bad.w,1,0xff800000u);
    p.event(1025,bad);
    Message reject{};
    assert(!decode(Accel,wire,p.ind(wire),reject));
    assert(interval(0)==0 && interval(100)==10000 && interval(25000)==20000 && interval(90000)==50000);
    Group g{};
    assert(g.link(3,412,1,true));
    assert(!g.link(3,412,1,true) && !g.link(3,412,8,false));
    auto &c=g.ch[0];
    assert(c.step(0,true).op==Op::None);
    auto a=c.step(1,false);
    assert(a.op==Op::Lookup && encode(0,a.op,a.id,0,a.txn,wire,sizeof wire)>12);
    assert(!g.rx(0,3,411,found,2) && g.rx(0,3,412,found,2));
    a=c.step(2,false);
    assert(a.op==Op::Start && a.us==50000);
    assert(encode(0,a.op,a.id,a.us,a.txn,wire,sizeof wire)>12);
    Sample sample;
    assert(!c.take(false,sample) && !c.usable);
    Message wrong=report;wrong.src.low++;
    assert(g.rx(0,3,412,wrong,28) && !c.received);
    assert(g.rx(0,3,412,report,32) && c.received==1 && c.take(false,sample));
    a=c.step(32,false);
    assert(a.op==Op::Stop && encode(0,a.op,a.id,a.us,a.txn,wire,sizeof wire)>12);
    Message ack{};
    ack.response=a.txn-1;
    c.reply(ack,35);assert(c.active);
    ack.response=a.txn;
    c.reply(ack,38);
    assert(!c.active && c.step(4000,false).op==Op::None);
    assert(c.change(16000) && c.step(4001,false).us==10000);
    c.reply(report,4008);
    assert(c.take(false,sample) && !c.take(false,sample));
    a=c.step(4010,true);assert(a.op==Op::Stop);
    ack.response=a.txn;
    c.reply(ack,4012);
    assert(c.step(5000,true).op==Op::None && c.step(5001,false).op==Op::Start);
    assert(g.link(3,412,1,false) && !g.rx(0,3,412,report,5012) && !c.usable);
    assert(g.link(3,413,2,true) && c.step(5013,false).op==Op::Lookup && c.requested==10000);
    for(unsigned i=1;i<=8;i++)assert((c.step(5013+i*1500,false).op==Op::Lookup)==(i<5));
    c.reply(found,20000);
    assert(c.step(20000,false).op==Op::Start);
    assert(c.step(20500,false).op==Op::Start && c.step(21000,false).op==Op::Start);
    assert(c.step(21500,false).op==Op::Stop && c.blocked);
    assert(c.change(20000) && !c.blocked);
    puts("BMI3x0 routing, 80k unit conversions, batched events, feature intervals, dark and PD reset OK");
}
