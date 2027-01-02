// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "../dp/HesAltMode.h"
#include <cassert>
#include <cstdio>
#include <initializer_list>
#include <cstring>
using namespace hesdp;
using namespace hesusb;
struct Port {
    Alt a{};
    TypeC cc{};
    Connector c{};
    uint8_t packet[32]{};
    uint64_t pair(){return c.snapshot(cc,a);}
    unsigned current(){return unsigned(pair());}
    unsigned dp(){return unsigned(pair()>>32);}
    void alt(unsigned m,unsigned pin,unsigned orientation,unsigned flags,unsigned svid=Alt::display){
        memset(packet,0,sizeof packet);
        ucsi_put32(packet,Alt::owner);ucsi_put32(packet+4,2u);
        ucsi_put32(packet+8,Alt::notice|(svid<<16));
        packet[13]=orientation;packet[14]=m;packet[20]=pin|flags;
        assert(a.receive(packet,32));
    }
    void response(){
        uint8_t response[16]={};
        ucsi_put32(response,Alt::owner);ucsi_put32(response+4,1);ucsi_put32(response+8,Alt::command);
        assert(a.receive(response,sizeof response));
    }
    void send(unsigned cmd,unsigned now=1){
        a.tick(now);assert(a.bytes==24);
        uint8_t expected[24]={12,128,0,0,1,0,0,0,21,0,0,0,uint8_t(cmd)};
        assert(!memcmp(a.packet,expected,24));
        a.sent(now);assert(!a.bytes && a.inflight==cmd);a.tick(now+2);assert(!a.bytes);
    }
};
int main(int argc,char **argv){
    if(argc==2 && !strcmp(argv[1],"--pins")){
        for(unsigned p=3;p<=6;++p)for(unsigned o=0;o<=1;++o){
            Port s;s.alt(0,p,o,64);
            assert(roleOf(s.current())==Role::Display && Alt::connected(s.dp()));
            printf("%u %u %u %u\n",p,o,Alt::lanes(s.dp()),unsigned(Alt::flipped(s.dp())));
        }
        return 0;
    }
    assert(argc==1);
    // Real F5YoQz Type-C statuses. A cable losing its USB function
    // during PD must not take the controller through Host on its way
    // to the display. Exercise both orders of PAN and connector status.
    for(bool panFirst:{false,true})for(unsigned pin:{3u,4u,5u,6u})for(unsigned flip:{0u,1u}){
        Port s;
        auto status=[&](unsigned raw,uint64_t now){
            s.cc.staged=raw;s.cc.haveStatus=true;s.cc.complete(now);
            return roleOf(s.current());
        };
        assert(status(0x202a0800,1)==Role::Device);
        assert(status(0,30)==Role::Detached);
        assert(status(0x803d5804,100)==Role::PowerOnly && s.cc.cableUntil);
        if(panFirst)s.alt(0,pin,flip,64);
        assert(status(0x801b0804,461)==(panFirst?Role::Display:Role::PowerOnly));
        assert(!s.cc.cableUntil);
        if(!panFirst)s.alt(0,pin,flip,64);
        assert(roleOf(s.current())==Role::Display && Alt::connected(s.dp()));
        assert(Alt::pin(s.dp())==pin && Alt::flipped(s.dp())==bool(flip));
        assert(status(0,1600)==Role::Detached && !s.dp());
        assert(status(0x202a0800,2000)==Role::Device);
    }
    puts("HES F5YoQz: 16 cable/PD/PAN orders, DP-only before xHCI, Mac reattach OK");
    for(unsigned mux=0;mux<5;mux++)for(unsigned p=0;p<=7;p++)
    for(unsigned o=0;o<=3;o++){
        Port s;s.cc.publish(Role::Host);
        unsigned before=s.current();s.send(16);s.response();
        s.alt(mux,p,o,64);
        s.send(17);s.response();assert(!s.a.busy() && s.a.subscribed);
        const unsigned byPin=(p==3 || p==5)?2u:(p==4 || p==6)?3u:0u;
        if(o>1 || !byPin || (mux>1 && mux!=byPin)){
            assert(!s.dp() && before==s.current());continue;
        }
        const auto id=s.current();
        assert(id!=before && roleOf(id)==Role::Host && Alt::flipped(s.dp())==bool(o));
        assert(Alt::connected(s.dp()) && Alt::lanes(s.dp())==(byPin==2?4:2));
        unsigned event=s.dp();
        s.alt(1,0,o,0,0x1234);assert(s.dp()==event && s.current()==id);
        s.alt(mux,p,o,64);assert(s.dp()==event);
        for(unsigned n=0;n<4;n++){
            s.alt(mux,p,o,192);
            assert(Alt::irq(s.dp()) && Alt::connected(s.dp()) && s.current()==id && s.dp()!=event);
            event=s.dp();
        }
        s.alt(byPin,p,o,0);assert(!Alt::connected(s.dp()) && s.current()==id);
        s.alt(mux,p,o,64);assert(Alt::connected(s.dp()) && s.current()==id);
        s.alt(0,0,2,0,0x0);
        assert(!s.dp() && s.current()!=id);
        s.alt(mux,p,o,64);assert(s.dp());
        s.cc.publish(Role::Detached);
        assert(!s.dp() && !s.a.mode && roleOf(s.current())==Role::Detached);
        s.cc.publish(Role::Host);assert(!s.dp());
    }
    {Port s;s.alt(2,3,0,64);
     assert(Alt::connected(s.dp()) && roleOf(s.current())==Role::Display);
     s.cc.publish(Role::PowerOnly);
     assert(roleOf(s.current())==Role::Display && s.dp());
     s.cc.publish(Role::Device);assert(!s.dp() && !s.a.mode);
     s.cc.publish(Role::Host);assert(!s.dp());}
    // A DP adapter need not ever enumerate as a USB peripheral. Its
    // dedicated notification can precede the first successful UCSI read.
    for(unsigned p:{3u,4u,5u,6u}){
        Port s;
        s.alt(0,p,1,64);
        const unsigned route=s.current();
        assert(roleOf(route)==Role::Display && Alt::connected(s.dp()));
        assert(Alt::lanes(s.dp())==((p&1u)?4u:2u) && Alt::flipped(s.dp()));
        s.cc.publish(Role::PowerOnly);
        assert(s.current()==route); // no needless reset when UCSI catches up
        s.cc.expires=3500;s.cc.expire(3500);
        assert(s.current()==route && Alt::connected(s.dp()));
        s.cc.publish(Role::PowerOnly);assert(s.current()==route);
        s.alt(1,p,1,192);assert(s.current()==route && Alt::irq(s.dp()));
        s.alt(0,p,1,0);assert(!Alt::connected(s.dp()));
        s.cc.publish(Role::Detached);assert(!s.dp());
        s.alt(0,p,0,64);assert(!s.dp()); // defer until attach is confirmed
        s.cc.publish(Role::Host);assert(Alt::connected(s.dp()));
        s.cc.publish(Role::Unknown);
        assert(Alt::connected(s.dp()) && roleOf(s.current())==Role::Display);
        s.cc.publish(Role::Host);assert(Alt::connected(s.dp()));
        s.cc.publish(Role::Unknown);s.a.reset();assert(!s.dp()); // GLINK down
        s.cc.publish(Role::Host);assert(!s.dp());
    }
    {Port s;
     s.cc.publish(Role::Device);s.current();s.alt(2,3,0,64);
     assert(!s.dp() && roleOf(s.current())==Role::Device);
     s.cc.publish(Role::PowerOnly);assert(Alt::connected(s.dp()));
     s.alt(0,3,2,64);assert(!s.dp());
     s.alt(0,3,1,64,0x1234);assert(!s.dp());
     s.alt(0,0,1,64);assert(!s.dp());}
    {Port s;
     for(unsigned i=0;i<4;i++){s.send(16,1+1300*i);s.a.tick(1002+1300*i);}
     s.a.tick(6000);assert(!s.a.bytes);
     s.cc.publish(Role::Detached);s.current();s.a.tick(6100);assert(!s.a.bytes);
     s.cc.publish(Role::PowerOnly);s.current();s.send(16,6200);s.response();assert(s.a.subscribed);}
    {Port s;s.send(16);s.a.tick(1010);assert(!s.a.inflight && !s.a.bytes);
     s.send(16,1300);s.response();assert(s.a.subscribed);
     s.alt(2,3,0,64);s.send(17,1400);s.a.tick(2400);assert(!s.a.inflight && !s.a.pending);
     s.a.tick(2600);assert(!s.a.bytes);
     s.a.reset();assert(!s.a.subscribed && !s.a.busy() && !s.a.mode);}
    {Port s;assert(!s.a.receive(nullptr,32));s.cc.publish(Role::Host);
     s.alt(3,4,1,64);auto last=s.dp();
     for(unsigned len=0;len<32;len++)assert(s.a.receive(s.packet,len)==(len>=12));
     assert(s.dp()==last && s.a.pending==1);
     s.packet[12]=1;assert(s.a.receive(s.packet,32) && s.a.pending==1);
     for(unsigned i=0;i<100;i++)s.alt(3,4,1,64);
     assert(s.a.pending==32 && s.a.errors && s.dp()==last);
     ucsi_put32(s.packet,QCOM_UCSI_OWNER);assert(!s.a.receive(s.packet,32));}
    puts("HES .117 single-port PAN, HPD IRQ, DP-only, USB + DP, unplug and bounded ACKs OK");
}
