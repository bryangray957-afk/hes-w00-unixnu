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
    {
        // Each reject category is counted separately on a real endpoint.
        // A failure must not overwrite a previously decoded sample.
        Message guarded=report;
        auto fails=[&](size_t n,Reject expected){
            Reject stage=Reject::Count;
            assert(!decode(Accel,wire,n,guarded,&stage) && stage==expected);
            assert(guarded.ready && same(guarded.src,report.src) &&
                   !memcmp(&guarded.sample,&report.sample,sizeof(Sample)));
        };
        Payload partial,z,split,all,oem;
        qshpb_put_uint64(&z.w,1,0);
        uint8_t yz[]={0,0,0x80,0x3f,0x0a,0xe8,0x1c,0xc1};
        qshpb_put_fixed32(&split.w,1,0);
        qshpb_put_bytes(&split.w,1,yz,sizeof yz);
        qshpb_put_uint64(&oem.w,2,42);
        all.event(130,z);all.event(1025,split);all.event(0x777,oem);
        all.id(1,sensor);
        auto n=all.ind(wire);
        Reject decoded=Reject::Event;
        Message ok{};
        assert(decode(Accel,wire,n,ok,&decoded) && decoded==Reject::Count &&
               ok.ready && ok.notices==2 && !ok.fault && !ok.code &&
               !memcmp(&ok.sample,&report.sample,sizeof(Sample)));
        for(size_t i=0;i<n;i++)fails(i,Reject::Envelope);
        assert(n*2-7<=sizeof wire);
        memcpy(wire+n,wire+7,n-7);qsh_wr16(wire+5,uint16_t(2*(n-7)));
        fails(2*n-7,Reject::Envelope);
        n=all.ind(wire);qsh_wr16(wire+10,uint16_t(n-13));
        fails(n,Reject::Envelope);
        n=all.ind(wire);wire[0]=QSH_QMI_TYPE_RESP;
        fails(n,Reject::Response);
        Payload inv,unknown,none,zero;
        inv.id(1,sensor);inv.id(1,sensor);inv.event(1025,t);
        fails(inv.ind(wire),Reject::Event);
        none.id(1,{0,0});none.event(1025,t);
        fails(none.ind(wire),Reject::Source);
        unknown.id(1,lookup);unknown.event(768,oem);
        fails(unknown.ind(wire),Reject::Discovery);
        qshpb_put_fixed32(&partial.w,1,0);
        qshpb_put_fixed32(&partial.w,1,0);
        zero.id(1,sensor);zero.event(1025,partial);zero.event(1025,t);
        fails(zero.ind(wire),Reject::Vector);
        qshpb_put_fixed32(&split.w,1,0x7fc00000u);
        Sample never{};
        assert(!vector(Accel,split.data,split.w.pos,never));
    }
    // 768 from a physical device is the configuration, even when the
    // source is the last field or the data vector precedes that event.
    Payload cfg;
    qshpb_put_fixed32(&cfg.w,1,rateBits(50000));
    for(unsigned order=0;order<4;order++){
        Payload packet,blank;
        if(order&1)packet.id(1,sensor);
        if(order&2)packet.event(1025,t);
        packet.event(768,cfg);
        packet.event(129,blank);
        if(!(order&2))packet.event(1025,t);
        if(!(order&1))packet.id(1,sensor);
        Message mix{};
        assert(decode(Accel,wire,packet.ind(wire),mix));
        assert(mix.configs==1 && mix.notices==1 && mix.ready && !valid(mix.found));
        assert(!memcmp(&mix.sample,&report.sample,sizeof(Sample)));
    }
    Payload emptyId,emptyReq,fake,badId,badReq;
    qshpb_put_bytes(&emptyId.w,1,(const uint8_t*)"gyro",5);
    emptyReq.event(768,emptyId);emptyReq.id(1,lookup);
    Message reply{};
    assert(decode(Gyro,wire,emptyReq.ind(wire),reply) && reply.empty && !valid(reply.found));
    assert(!decode(Accel,wire,emptyReq.ind(wire),reply));
    qshpb_put_bytes(&badId.w,1,(const uint8_t*)"gy\0ro",5);
    badReq.id(1,lookup);badReq.event(768,badId);
    assert(!decode(Gyro,wire,badReq.ind(wire),reply));
    fake.id(1,lookup);fake.event(768,cfg);fake.event(1025,t);
    assert(!decode(Accel,wire,fake.ind(wire),reply));
    Payload failed,why;
    qshpb_put_uint64(&why.w,1,11);
    failed.event(130,why);failed.event(1025,t);failed.id(1,sensor);
    Message failure{};
    assert(decode(Accel,wire,failed.ind(wire),failure) && failure.fault && failure.code==11 && !failure.ready);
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
    {
        Channel z{};
        unsigned tm=1;
        for(unsigned wait:{4000,15000,60000,0}){
            for(int i=0;i<5;i++){
                assert(z.step(tm,false).op==Op::Lookup);
                z.reply(reply,tm);
                if(i!=4)tm+=1500;
            }
            assert(z.blocked && z.step(tm+100,false).op==Op::None);
            if(!wait)break;
            assert(!z.rearm(tm+wait-1,false,false));
            assert(!z.rearm(tm+wait,true,true));
            tm+=wait;assert(z.rearm(tm,false,false));
        }
        assert(!z.rearm(tm+100000,false,false));
        assert(z.rearm(tm+100001,false,true) && !z.retries);
    }
    {
        Channel z{};
        z.reply(found,1);
        assert(z.step(1,false).op==Op::Start);
        a=z.step(1251,false);
        assert(z.blocked && a.op==Op::Stop && !z.rearm(10000,false,true));
        ack.response=a.txn;z.reply(ack,2000);
        assert(!z.rearm(5250,false,false) && z.rearm(5251,false,false));
        assert(z.step(5251,false).op==Op::Lookup);
        z.reply(found,5300);
        assert(z.step(5300,false).op==Op::Start);
        z.reply(failure,5301);
        assert(z.active && !z.blocked && z.step(5302,false).op==Op::None);
        z.reply(report,5303);assert(z.take(false,sample));
        a=z.step(5303,false);assert(a.op==Op::Stop);
        z.delivered(false,5303);
        assert(z.blocked && !z.published && !z.rearm(25000,false,true));
        ack.response=a.txn;z.reply(ack,5304);
        assert(!z.rearm(9303,false,false) && z.rearm(20303,false,false));
        z.reply(found,20304);assert(z.step(20304,false).op==Op::Start);
        z.reply(report,20305);
        assert(!z.take(true,sample) && !z.probed);
        a=z.step(20305,true);assert(a.op==Op::Stop);
        ack.response=a.txn;z.reply(ack,20306);
        assert(z.step(90000,false).op==Op::Start && !z.blocked);
        z.reply(report,90001);assert(z.take(false,sample));z.delivered(true,90001);
        assert(!z.retries && z.published);
        Message other=found;other.found.low++;
        z.reply(other,90002);
        assert(z.replacing && same(z.id,sensor));
        a=z.step(90002,false);assert(a.op==Op::Stop);
        assert(z.step(90003,false).op==Op::None);
        ack.response=a.txn;z.reply(ack,90004);
        assert(same(z.id,other.found) && !z.replacing && !z.active);
        assert(z.step(90005,false).op==Op::Start);
        z.reply(report,90006);assert(!z.take(false,sample));
    }
    {
        Channel z{};
        z.reply(found,0);z.probed=z.published=true;
        assert(z.step(1000,false).op==Op::None);
        z.test(1000);
        assert(z.step(1000,false).op==Op::Start && !z.requested && z.active==50000);
        for(unsigned t=1050;t<4500;t+=50){
            z.reply(report,t);assert(z.take(false,sample));
            assert(z.step(t,false).op==Op::None);
        }
        a=z.step(4500,false);assert(a.op==Op::Stop && !z.requested && !z.manualEnd);
        z.test(4510);assert(!z.manualEnd);
        ack.response=a.txn;z.reply(ack,4550);
        z.test(8000);assert(z.step(8000,false).op==Op::Start);
        assert(z.step(8100,true).op==Op::Stop && !z.manualEnd);
        assert(z.change(10000));z.test(9000);assert(z.requested==10000 && !z.manualEnd);
    }
    puts("BMI3x0 routing, 80k units, .117 config+samples, bounded manual test, recovery, HID failures, sleep and PD reset OK");
}
