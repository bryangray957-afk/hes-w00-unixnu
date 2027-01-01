#include "HesRgb.h"
#include "HesSensorRoutes.h"
#include "QcomQrtr.h"
#include <cassert>
#include <cstdio>
#include <initializer_list>
#include "qsh-payload.h"
using namespace hes::rgb;
constexpr QshSuid sensor{0xafe5ULL,0xe70388346ULL};
static Reply announcement(QshSuid src,const char *kind){
    Payload outer,lookup;
    lookup.id(2,sensor);
    qshpb_put_bytes(&lookup.w,1,reinterpret_cast<const uint8_t*>(kind),strlen(kind));
    outer.id(1,src);
    outer.event(QSH_MSGID_SUID_EVENT,lookup);
    Reply r{};
    uint8_t b[512];
    size_t count=outer.ind(b);
    for(unsigned i=0;i<count;i++)assert(!decode(b,i,r));
    assert(decode(b,count,r)==((!strcmp(kind,name) || !strcmp(kind,registryName)) && hes::motion::same(src,hes::motion::lookup)));
    return r;
}
static Reply lights(unsigned msg,unsigned flags){
    Payload outer,data;
    outer.id(1,sensor);
    for(unsigned i=0;i<6;i++){
        Payload hw;
        qshpb_put_uint64(&hw.w,1,first+(flags==1?0:i));
        qshpb_put_uint64(&hw.w,2,i);
        qshpb_put_uint64(&hw.w,3,flags==2?8:10);
        qshpb_put_uint64(&hw.w,4,flags==3?200:33);
        if(flags!=4 || i<2)data.add(1,hw);
    }
    outer.event(msg,data);
    uint8_t b[512];
    Reply r{};
    assert(decode(b,outer.ind(b),r));
    assert(r.list && r.error==(flags>0 && flags<4));
    return r;
}
static void complete(Controller &c,const Action &a,bool fail,uint64_t now){
    uint8_t response[14]={2,0,0,0x20,0,7,0,2,4,0,uint8_t(fail),0,0,0};
    qsh_wr16(response+1,a.txn);
    Reply r{};
    assert(decode(response,sizeof response,r));
    c.reply(r,now,endpoint(a.op));
}
static void discover(Controller &c,unsigned mode=0){
    auto firstLookup=c.step(0,false);
    Packet packet;
    assert(firstLookup.op==Op::Registry && packet.encode(firstLookup));
    auto reg=announcement(hes::motion::lookup,registryName);
    assert(reg.registry);
    c.reply(reg,1,endpoint(Op::Lookup));
    assert(!c.registry && !c.step(1,false).txn);
    c.reply(reg,2,endpoint(Op::Registry));
    assert(c.registry && !c.available);
    auto a=c.step(3,false);
    assert(a.op==Op::Lookup && packet.encode(a));
    complete(c,a,false,4);
    c.reply(announcement(hes::motion::lookup,name),10,endpoint(Op::Lookup));
    assert(!c.step(15,false).txn);
    a=c.step(40,false);
    assert(a.op==Op::List && packet.encode(a));
    if(mode==5)c.step(800,false);
    else c.reply(lights(mode?ListId:ResultId,mode),50,port);
    assert(!c.waiting() && !c.pending.txn && !c.lit);
}
int main(){
    // Valid zero ordinal, future fields and unrelated events. Neither
    // unknown events nor an explicit NO_ERROR are an empty SUID update.
    for(unsigned k=0;k<5;k++){
        Payload outer,data,hw,unknown,flush,status;
        qshpb_put_uint64(&hw.w,1,first+(k==1));
        qshpb_put_uint64(&hw.w,3,application);
        if(k==2)qshpb_put_uint64(&hw.w,3,application);
        if(k==3)qshpb_put_uint64(&hw.w,4,34);
        qshpb_put_uint64(&hw.w,38,99);
        qshpb_put_uint64(&data.w,10,109);
        data.add(1,hw);
        outer.id(1,sensor);
        outer.event(0x519,unknown);
        qshpb_put_fixed32(&flush.w,1,0x404);
        outer.add(2,flush);
        if(k==4){
            Payload failure;
            qshpb_put_uint64(&failure.w,1,7);
            outer.event(hes::sns::errorEvent,failure);
        }
        outer.event(ListId,data);
        qshpb_put_uint64(&status.w,1,0);
        outer.event(hes::sns::errorEvent,status);
        Reply r{};uint8_t buffer[512];
        assert(decode(buffer,outer.ind(buffer),r) && !r.lookup && r.list && r.error==(k!=0));
        if(!k)assert(r.mask==1);
        if(k==4)assert(r.eventError==7);
    }
    {
        Controller ctl;discover(ctl,1);
        assert(ctl.disabled && !ctl.retry(30049) && ctl.retry(30050));
        auto a=ctl.step(30050,false);assert(a.op==Op::Registry);
        ctl.reply(announcement(hes::motion::lookup,registryName),30051,endpoint(a.op));
        auto b=ctl.step(30052,false);assert(b.op==Op::Lookup);
        ctl.reply(announcement(hes::motion::lookup,name),30055,endpoint(b.op));
        assert(ctl.step(30120,false).op==Op::List);
        ctl.step(31130,false);
        assert(!ctl.available && !ctl.request({HesRgbSolid,1,2,0},false));
    }
    for(unsigned wanted=2;wanted<=3;wanted++)for(unsigned k=0;k<wanted;k++)
        for(unsigned fails=0;fails<4;fails++){
            QcomQrtr q{};
            q.local_count=1;
            q.local[0].port=99;
            unsigned attempts[3]={};
            auto add=[&](unsigned p){
                if(++attempts[p-port]<=fails && p-port==k)return false;
                q.local[q.local_count++].port=p;
                return true;
            };
            bool ok=hes::sensor::routes(q,port,wanted,add);
            assert(ok==(fails<3) && q.local_count==1+(ok?wanted:0));
            assert(q.local[0].port==99 && attempts[k]==(ok?fails+1:3));
            for(unsigned i=0;i<wanted;i++)assert(q.local[i+1].port==(ok?port+i:0));
            if(ok)assert(!hes::sensor::routes(q,port,wanted,add));
            q.hello_received=1;
            assert(!hes::sensor::routes(q,port,wanted,add));
        }
    {
        Payload outer,event;
        outer.id(1,hes::motion::lookup);
        qshpb_put_bytes(&event.w,1,reinterpret_cast<const uint8_t *>(name),sizeof name);
        const QshSuid other{333,222};
        event.id(2,other);event.id(2,other);event.id(2,sensor);
        outer.event(QSH_MSGID_SUID_EVENT,event);
        Reply r{};uint8_t data[512];
        assert(decode(data,outer.ind(data),r) && r.candidates.count==2);
        for(unsigned how=0;how<4;how++){
            Controller p;
            p.registry=true;
            assert(p.step(0,false).op==Op::Lookup);
            p.reply(r,1,endpoint(Op::Lookup));
            auto a=p.step(60,false);
            assert(a.op==Op::List && hes::motion::same(a.id,other) && !p.available);
            assert(!p.request({HesRgbSolid,1,0x443322,0},false));
            auto late=lights(ListId,0);late.src=other;
            if(how==1)complete(p,a,true,61);
            if(how==2){auto wrong=lights(ListId,1);wrong.src=other;p.reply(wrong,61,port);}
            auto b=p.step(800,false);
            assert(b.op==Op::List && hes::motion::same(b.id,sensor));
            p.reply(late,801,port);assert(!p.available && p.pending.txn==b.txn);
            if(how==3){
                p.step(1600,false);
                assert(!p.confirmed && !p.available && !p.waiting());
                assert(!p.retry(1700) && p.retry(33000));
            }else{
                p.reply(lights(ListId,0),802,port);
                assert(p.available==HesRgbAll && p.confirmed==1);
            }
        }
        for(unsigned n=0;n<7;n++)event.id(2,{n+1,33});
        Payload overflow;
        overflow.id(1,hes::motion::lookup);
        overflow.event(QSH_MSGID_SUID_EVENT,event);
        assert(!decode(data,overflow.ind(data),r));
    }
    (void)announcement(sensor,name);
    (void)announcement(hes::motion::lookup,"accel");
    const HesRgbRequest all{HesRgbSolid,63,0x79ddea,0},effect{HesRgbRainbow,63,0,4};
    for(unsigned k=0;k<=5;k++){
        Controller c;discover(c,k);
        assert(!c.request(all,true));
        if(k>0 && k<4){assert(!c.available && !c.request(all,false));continue;}
        assert(c.confirmed==(k==5?2u:1u));
        if(k==4){
            assert(c.available==3 && !c.request(all,false));
            assert(c.request({HesRgbPulse,1,0xffaa33,2},false));continue;
        }
        assert(c.request(all,false) && !c.request(all,false));
        Packet packet;
        for(unsigned i=0;i<6;i++){
            uint64_t now=901+40*i;
            auto a=c.step(now,false);
            assert(a.op==Op::State && a.zone==i && a.txn && packet.encode(a));
            Reply fake{};fake.txn=a.txn+1;
            c.reply(fake,now+1,port);
            assert(c.pending.txn==a.txn);
            complete(c,a,false,now+2);
            assert(!c.step(now+32,false).txn);
        }
        assert(c.lit==63 && !c.waiting() && c.accepted==6);
        assert(c.request(effect,false));
        auto run=c.step(1200,false);
        assert(run.op==Op::Effects && packet.encode(run)<1024 && packet.encode(run)>512);
        complete(c,run,false,1210);
        assert(!c.expire(1210+duration*4-1,false));
        assert(c.expire(1210+duration*4,false));
        for(unsigned i=0;i<6;i++){
            auto a=c.step(10000+40*i,false);
            assert(a.zone==i && !a.effect.mode);
            complete(c,a,false,10010+40*i);
        }
        assert(!c.waiting() && !c.lit);
        assert(c.request(effect,false));
        auto dark=c.step(10400,false);
        complete(c,dark,false,10410);
        assert(c.expire(10415,true));
        for(unsigned i=0;i<18;i++){
            auto off=c.step(10500+120*i,true);
            assert(off.op==Op::State && off.zone==i/3 && !off.effect.mode);
            complete(c,off,true,10510+120*i);
        }
        assert(!c.waiting() && !c.expire(20000,true) && c.bad==18);
        c.link();
        complete(c,dark,false,20001);
        assert(!c.lit && !c.available && c.accepted==14);
    }
    Controller c;discover(c);
    assert(!c.request({HesRgbWave,64,1,3},false));
    assert(!c.request({HesRgbPulse,63,0x1ffffff,3},false));
    assert(!c.request({HesRgbPulse,63,1,121},false));
    assert(!c.request({99,63,1,0},false));
    assert(c.request(all,false));
    auto a=c.step(100,false);
    assert(a.txn);
    auto dark=c.step(820,true);
    assert(dark.txn && !dark.effect.mode && dark.zone==0);
    complete(c,dark,false,830);
    assert(!c.waiting() && !c.lit);
    for(unsigned scenario=0;scenario<3;++scenario){
        Controller ctl;discover(ctl);
        assert(ctl.request(effect,false));
        auto sent=ctl.step(100,false);
        assert(sent.op==Op::Effects);
        if(scenario==0)ctl.blank(); // press and release before the next maintenance tick
        if(scenario==1)assert(ctl.request({0,63,0,0},false)); // explicit stop while in flight
        if(scenario==2){ // lost connection, never replay colors after SUID discovery
            ctl.link();ctl.link();
            auto reg=ctl.step(102,false);assert(reg.op==Op::Registry);
            ctl.reply(announcement(hes::motion::lookup,registryName),103,endpoint(reg.op));
            auto q=ctl.step(104,false);assert(q.op==Op::Lookup);
            ctl.reply(announcement(hes::motion::lookup,name),110,endpoint(q.op));
            auto get=ctl.step(140,false);assert(get.op==Op::List);
            ctl.reply(lights(ResultId,0),150,port);
        }
        complete(ctl,sent,false,160);
        assert(ctl.waiting() && ctl.status(true,false,-2).power==-2);
        for(unsigned j=0;j<6;++j){
            auto k=ctl.step(200+j*40,false);
            assert(k.op==Op::State && k.effect.mode==0 && k.zone==j);
            complete(ctl,k,false,210+j*40);
        }
        assert(!ctl.waiting() && !ctl.lit && !ctl.revoke && ctl.request(effect,false));
    }
    for(unsigned mask=1;mask<=HesRgbAll;++mask){
        for(unsigned mode:{unsigned(HesRgbSolid),unsigned(HesRgbRainbow)}){
            for(unsigned stop=0;stop!=3;++stop){
                Controller ctl;discover(ctl,5);
                auto cmd=mode==HesRgbSolid?all:effect;
                cmd.mask=mask;
                assert(ctl.request(cmd,false));
                auto in=ctl.step(900,false);
                assert(ctl.maySend(in,false) && !ctl.maySend(in,true));
                if(stop==1)ctl.blank();
                if(stop==2)assert(ctl.request({0,63,0,0},false));
                if(stop)assert(!ctl.maySend(in,false));
                auto live=lights(ResultId,4);
                ctl.reply(live,909,port); // late inventory of zones 0 and 1 only
                const unsigned sent=mode==HesRgbSolid?1u<<in.zone:mask;
                if(sent&~3u)assert(!ctl.pending.txn && !ctl.maySend(in,false));
                complete(ctl,in,(mask&1)!=0,910);
                ctl.blank();
                for(unsigned i=1;i<=4;i++){
                    auto off=ctl.step(1000+i*125,false);
                    if(!off.txn)continue;
                    assert(off.op==Op::State && off.zone<2 && !off.effect.mode && ctl.maySend(off,true));
                    complete(ctl,off,false,1001+i*125);
                }
                assert(!ctl.waiting() && !ctl.lit && !ctl.failedOff && !ctl.revoke);
                assert(ctl.request({HesRgbSolid,3,0x123456,0},false));
            }
        }
    }
    Controller lost;
    for(unsigned j=0;j<3;j++){
        auto q=lost.step(j*5600,false);
        assert(q.op==Op::Registry && !lost.registry && !lost.attempts);
        assert(!lost.step(j*5600+4999,false).txn);
        assert(!lost.step(j*5600+5000,false).txn);
    }
    for(unsigned j=0;j<4;j++){
        auto q=lost.step(16800+j*1000,false);assert(q.op==Op::Lookup);
        complete(lost,q,true,16801+j*1000);
    }
    assert(!lost.waiting() && !lost.retry(22000) && lost.retry(51000) && lost.waiting());
    // A late response on the live subscription can arrive after all retries.
    lost.reply(announcement(hes::motion::lookup,name),52000,endpoint(Op::Lookup));
    assert(!lost.available && !lost.registry && hes::motion::same(lost.id,sensor));
    assert(lost.step(52001,false).op==Op::List);
    {
        Payload outer,idle,update,wrong;
        outer.id(1,hes::motion::lookup);
        const auto *type=reinterpret_cast<const uint8_t *>(name);
        qshpb_put_bytes(&idle.w,1,type,sizeof name);
        qshpb_put_bytes(&update.w,1,type,sizeof name-1);
        update.id(2,sensor);
        outer.event(QSH_MSGID_SUID_EVENT,idle);
        Reply r{};
        uint8_t data[512];
        assert(decode(data,outer.ind(data),r) && !hes::motion::valid(r.found));
        Controller pick;
        auto start=pick.step(0,false);
        pick.reply(announcement(hes::motion::lookup,registryName),1,endpoint(start.op));
        auto scoped=pick.step(2,false);
        Packet pkt{};
        assert(scoped.op==Op::Lookup && !scoped.includeNonDefault && pkt.encode(scoped));
        assert(pkt.msg[sizeof name+3]==0x18 && pkt.msg[sizeof name+4]==1);
        pick.reply(r,3,endpoint(Op::Registry));
        assert(!pick.sawEmpty);
        assert(!pick.available && !pick.step(5001,false).txn);
        assert(!pick.step(5002,false).txn && !pick.pending.txn);
        Payload noise,extra;
        noise.id(1,hes::motion::lookup);noise.event(0x519,extra);
        Reply none{};
        assert(decode(data,noise.ind(data),none) && !none.lookup);
        pick.reply(none,5220,endpoint(Op::Lookup));
        assert(!pick.sawEmpty);
        Controller missed=pick;
        pick.reply(r,5299,endpoint(Op::Lookup));
        assert(pick.sawEmpty && !pick.available);
        assert(missed.step(5602,false).includeNonDefault);
        auto expanded=pick.step(5602,false);
        assert(expanded.op==Op::Lookup && expanded.includeNonDefault && pkt.encode(expanded));
        assert(pkt.msg[sizeof name+3]==0x18 && !pkt.msg[sizeof name+4]);
        assert(!pick.available && !pick.request({HesRgbSolid,1,0xff,0},false));
        pick.reply(announcement(hes::motion::lookup,name),5610,endpoint(Op::Lookup));
        assert(pick.step(5650,false).op==Op::List);
        pick.link();
        assert(!pick.sawEmpty && pick.step(6000,false).op==Op::Registry);
        outer.event(QSH_MSGID_SUID_EVENT,update);
        assert(decode(data,outer.ind(data),r) && hes::motion::same(r.found,sensor));
        qshpb_put_bytes(&wrong.w,1,reinterpret_cast<const uint8_t *>(registryName),sizeof registryName);
        outer.event(QSH_MSGID_SUID_EVENT,wrong);
        assert(!decode(data,outer.ind(data),r));
    }
    {
        Controller c;discover(c);
        assert(c.request({HesRgbSolid,7,0x224466,0},false));
        Action a=c.step(100,false);
        uint8_t reply[]={2,0,0,32,0,25,0, 2,4,0,0,0,0,0, 16,8,0,1,2,3,4,5,6,7,8, 17,4,0,0,0,0,0};
        qsh_wr16(reply+1,a.txn);
        Reply r{};
        assert(decode(reply,sizeof reply,r) && r.result.hasService && !r.error);
        c.reply(r,101,endpoint(Op::Lookup));assert(!c.accepted);
        c.reply(r,102,port);assert(c.accepted==1 && c.serviceAcks==1);
        auto b=c.step(150,false);
        c.reply(r,151,port);assert(c.pending.txn==b.txn);
        qsh_wr16(reply+1,b.txn);
        reply[28]=4;
        assert(decode(reply,sizeof reply,r) && r.error);
        c.reply(r,152,port);
        assert(c.remaining==3 && c.command.mode==HesRgbOff && c.serviceError==4 && c.serviceAcks==1);
        for(unsigned k=0;k<2;k++){
            const auto off=c.step(210+k*50,false);
            assert(off.op==Op::State && off.zone==k && !off.effect.mode);
            complete(c,off,false,211+k*50);
        }
        assert(!c.lit && !c.remaining && !c.revoke);
        reply[25]=2;
        assert(!decode(reply,sizeof reply,r)); // Duplicate transport status.
        reply[25]=17;reply[26]=3;
        assert(!decode(reply,sizeof reply,r)); // Truncated service status.
        assert(c.request({HesRgbSolid,2,123,0},false));
        auto on=c.step(340,false);complete(c,on,false,341);
        assert(c.lit==2);
        Payload error,outer;
        outer.id(1,sensor);
        qshpb_put_uint64(&error.w,1,7);
        outer.event(hes::sns::errorEvent,error);
        uint8_t data[512];
        assert(decode(data,outer.ind(data),r) && r.eventError==7);
        c.reply(r,352,endpoint(Op::Registry));assert(!c.asynchronousError);
        c.reply(r,353,port);assert(c.asynchronousError==7 && c.revoke==2);
        auto off=c.step(390,false);assert(off.op==Op::State && off.zone==1 && !off.effect.mode);
        complete(c,off,false,392);assert(!c.waiting() && !c.lit);
    }
    puts("HES six-zone RGB, .117 profile, expiry, blank, hot stop, PD reset, stale ACK and bounded cleanup OK");
}
