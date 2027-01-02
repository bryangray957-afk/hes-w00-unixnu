// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "../usb/HesTypeC.h"
#include <cassert>
#include <initializer_list>
#include <cstdio>
using namespace hesusb;
struct Fake {
    TypeC port{};
    unsigned version=0x120;
    uint64_t now=100;
    uint8_t data[544]{};
    void reply(unsigned op,unsigned size,unsigned val=0,unsigned status=0){
        memset(data,0,sizeof data);
        ucsi_put32(data,QCOM_UCSI_OWNER);
        ucsi_put32(data+4,op==kUcsiOpNotify?2:1);
        ucsi_put32(data+8,op);
        if(op==kUcsiOpRead){
            ucsi_put32(data+12,version);
            ucsi_put32(data+16,val);
            ucsi_put32(data+28,status);
        }else ucsi_put32(data+12,val);
        assert(port.receive(data,size,++now));
    }
    void step(unsigned cmd=0){
        now=now>port.due?now:port.due;
        port.tick(now);
        const unsigned len=cmd?(version<=0x120?64:544):12;
        assert(port.bytes==len && !port.waiting);
        assert(ucsi_get32(port.packet)==QCOM_UCSI_OWNER && ucsi_get32(port.packet+4)==1);
        assert(ucsi_get32(port.packet+8)==(cmd?kUcsiOpWrite:kUcsiOpRead));
        if(cmd){
            assert(cmd==kUcsiAckChange || cmd==kUcsiAckCommand || cmd==kUcsiStatus ||
                   cmd==kUcsiReset || cmd==kUcsiCmdEnableMin || cmd==kUcsiGetCapability ||
                   cmd==TypeC::notifications);
            assert(ucsi_get32(port.packet+20)==cmd);
            for(unsigned i=12;i<len;i++)if(i<20 || i>23)assert(!port.packet[i]);
        }
        port.tick(++now);assert(port.bytes==len);
        port.sent();
        port.tick(++now);assert(!port.bytes && port.waiting);
    }
    void read(unsigned cci,unsigned status=0){
        step();
        reply(kUcsiOpRead,version<=0x120?64:544,cci,status);
    }
    void write(unsigned cmd){
        step(cmd);
        reply(kUcsiOpWrite,16);
    }
    void status(unsigned raw,Role role,bool ci=true){
        auto old=port.state();
        unsigned flag=ci?2:0;
        read(flag);write(kUcsiStatus);
        read(flag|kUcsiCciBusy);
        read(flag|kUcsiCciCommandComplete|0x900,raw);
        write(kUcsiAckCommand);
        assert(port.state()==old);
        read(flag|kUcsiCciAckComplete);
        if(ci){
            assert(port.state()==old);
            write(kUcsiAckChange);
            read(kUcsiCciAckComplete);
        }
        assert(!port.busy() && port.role==role && port.raw==raw && port.expires>now);
    }
};
int main(int argc,char **argv){
    if(argc==2 && !strcmp(argv[1],"--wire")){
        // Feed the actual TypeC request builder to the .117 comparison.
        for(unsigned v:{0x100u,0x110u,0x120u,0x200u,0x210u}){
            for(unsigned c=0;c<=6;c++){
                TypeC port{};
                port.wire.version=v;
                port.wire.buffer_bytes=v<=0x120?48:528;
                port.begin(c<=4?TypeC::Command(c):TypeC::Status,10);
                if(c>=5)port.phase=c==5?TypeC::AckCC:TypeC::AckCI;
                port.tick(11);
                assert(port.bytes && fwrite(port.packet,1,port.bytes,stdout)==port.bytes);
            }
        }
        return 0;
    }
    assert(argc==1);
    for(unsigned seq:{1u,2u,0x1fffffffu}){
        DeviceCable cable{};
        const auto now=(seq<<3)|unsigned(Role::Device);
        assert(!cable.changed(0) && !cable.bound);
        assert(parkGadget(roleOf(66)) && !parkGadget(roleOf(75)));
        assert(cable.changed(66) && !cable.bound && !cable.changed(66,true));
        assert(!cable.changed(unsigned(Role::Detached),true));
        assert(!cable.changed(now,true) && cable.bound==now);
        assert(!cable.changed(66,true) && cable.bound==now);
        assert(!cable.changed(now)); // same connection's address retry
        assert(cable.changed(now^8u) && cable.bound==now);
        for(auto role:{Role::Host,Role::Display,Role::Detached})
            assert(cable.changed((seq<<3)|unsigned(role),true));
    }
    constexpr unsigned attached=(1u<<19),data=attached|(1u<<21);
    constexpr unsigned ssd=data|(2u<<29)|(1u<<20);
    {
        Fake f{};f.version=0x210;
        constexpr unsigned cable=0x803d5804;
        f.status(cable,Role::PowerOnly);
        const uint64_t end=f.port.cableUntil;
        assert(end==f.now+TypeC::cableSettleMs);
        f.status(cable,Role::PowerOnly);
        assert(end==f.port.cableUntil);
        f.status(cable,Role::PowerOnly);
        f.status(cable,Role::Host);
        assert(f.now>=end && !f.port.cableUntil);
        const unsigned epoch=f.port.state();
        f.status(cable,Role::Host);
        assert(f.port.state()==epoch);
        f.status(0,Role::Detached);
        f.status(cable,Role::PowerOnly);
        f.status(ssd,Role::Host); // simple UFP need not wait
        assert(!f.port.cableUntil);
        f.status(0,Role::Detached);
        f.status(cable,Role::PowerOnly);
        f.port.expire(f.port.expires);
        assert(f.port.role==Role::Unknown && !f.port.cableUntil);
        f.status(cable,Role::PowerOnly);
        f.port.reset();
        assert(!f.port.cableUntil);
    }
    for(unsigned v:{0x110u,0x120u,0x200u,0x210u}){
        Fake f{};f.version=v;
        f.status(0,Role::Detached);
        f.status(attached|(1u<<29),Role::PowerOnly);
        f.status(data|(1u<<29),Role::Device,false);
        f.status(ssd,Role::Host);
        unsigned epoch=f.port.state();
        assert(!f.port.receive(nullptr,0,f.now));
        uint8_t battery[532]={14,128,0,0,1,0,0,0,0,0,1,0};
        assert(!f.port.receive(battery,532,f.now));
        f.reply(kUcsiOpNotify,24,2);
        assert(!f.port.due);
        f.status(ssd,Role::Host);
        assert(epoch==f.port.state());
        f.status(ssd|(1<<14),Role::Host);
        assert(epoch!=f.port.state());
        f.status(data|(4u<<29)|(3u<<16),Role::Host);
        f.status(data|(5u<<29),Role::PowerOnly);
        f.status(0,Role::Detached);
        f.status(ssd,Role::Host);
        f.step();
        f.reply(kUcsiOpWrite,16);
        assert(f.port.waiting);
        f.port.tick(f.port.deadline);
        assert(f.port.role==Role::Host && !f.port.waiting);
        f.port.tick(f.port.expires);
        assert(f.port.role==Role::Unknown);
        f.port.reset();
        f.status(ssd,Role::Host);
        f.port.reset();assert(f.port.role==Role::Unknown);
        f.step();f.reply(kUcsiOpRead,60);
        assert(!f.port.busy() && f.port.role==Role::Unknown);
        f.read(kUcsiCciCommandComplete);
        f.write(kUcsiAckCommand);f.read(kUcsiCciAckComplete);
        assert(f.port.role==Role::Unknown);
        f.read(0);f.write(kUcsiStatus);
        f.read(kUcsiCciCommandComplete|kUcsiCciError|0x400,ssd);
        f.write(kUcsiAckCommand);f.read(kUcsiCciAckComplete);
        assert(f.port.role==Role::Unknown);
        f.read(0);f.write(kUcsiStatus);
        f.read(kUcsiCciCommandComplete|0x400,ssd);
        f.write(kUcsiAckCommand);
        f.reply(kUcsiOpNotify,24,2);
        f.read(kUcsiCciAckComplete);
        assert(f.port.role==Role::Unknown);
        f.status(0,Role::Detached);
        f.status(ssd,Role::Host);
    }
    // .117 accepts 64-byte responses in the larger v2 mailbox. Never
    // downshift the following write or trust lengths crossing the trailer.
    {
        Fake f{};f.version=0x200;
        const auto compact=[&](unsigned cci,unsigned raw=0){
            f.step();f.reply(kUcsiOpRead,64,cci,raw);
        };
        compact(0);f.write(kUcsiStatus);
        compact(kUcsiCciCommandComplete|0x1300,ssd);
        f.write(kUcsiAckCommand);compact(kUcsiCciAckComplete);
        assert(f.port.role==Role::Host && f.port.wire.buffer_bytes==528);
        f.port.reset();
        compact(0);f.write(kUcsiStatus);
        compact(kUcsiCciCommandComplete|0x2100,ssd);
        f.write(kUcsiAckCommand);compact(kUcsiCciAckComplete);
        assert(f.port.role==Role::Unknown && f.port.errors);
        f.port.reset();f.read(0);f.write(kUcsiStatus);
        f.step();f.reply(kUcsiOpRead,540,kUcsiCciCommandComplete|0x900,ssd);
        assert(f.port.role==Role::Unknown && !f.port.busy());
    }
    // A PPM that reports its version but cannot return status: try
    // the UCSI 2.1 initialization once. No status from a setup response.
    for(bool preReset:{false,true}){
        Fake f{};f.version=0x210;
        auto miss=[&](){
            f.read(0);f.write(kUcsiStatus);
            f.read(kUcsiCciCommandComplete|kUcsiCciError);
            f.write(kUcsiAckCommand);f.read(kUcsiCciAckComplete);
            assert(f.port.lastFault==TypeC::InvalidStatus && !f.port.seenStatus);
        };
        if(!preReset){
            miss();miss();
            assert(f.port.misses==2);
            f.read(0);f.write(kUcsiReset);
            f.read(0);f.read(kUcsiCciBusy);f.read(kUcsiCciResetComplete);
        }else f.read(kUcsiCciResetComplete);
        auto done=[&](){
            f.write(kUcsiAckCommand);f.read(kUcsiCciAckComplete);
            assert(f.port.role==Role::Unknown && !f.port.raw);
        };
        f.write(kUcsiCmdEnableMin);f.read(kUcsiCciCommandComplete);done();
        f.write(kUcsiGetCapability);
        f.step();
        uint8_t cap[544]={};
        ucsi_put32(cap,QCOM_UCSI_OWNER);ucsi_put32(cap+4,1);ucsi_put32(cap+8,kUcsiOpRead);
        ucsi_put32(cap+12,f.version);ucsi_put32(cap+16,kUcsiCciCommandComplete|0x1000);
        ucsi_put32(cap+28,ssd);cap[32]=1;
        assert(f.port.receive(cap,sizeof cap,++f.now));done();
        f.write(TypeC::notifications);f.read(kUcsiCciCommandComplete);done();
        assert(f.port.setupProgress()==3);
        f.write(kUcsiStatus);f.read(kUcsiCciCommandComplete|0x900,ssd);
        f.write(kUcsiAckCommand);f.read(kUcsiCciAckComplete);
        assert(f.port.role==Role::Host && f.port.setupProgress()==7);
        f.status(0,Role::Detached);
        f.port.reset();
        assert(!f.port.setupProgress() && !f.port.misses);
    }
    {
        Fake f{};f.version=0x210;f.port.misses=2;
        f.read(0);f.write(kUcsiReset);
        f.port.tick(f.port.deadline);f.now=f.port.deadline;
        assert(f.port.lastFault==TypeC::Deadline && f.port.setupTried);
        f.status(ssd,Role::Host);
        f.now=f.port.expires;f.port.expire(f.now);
        f.status(0,Role::Detached);
    }
    {
        Fake f{};f.version=0x210;f.port.misses=2;
        f.read(0);f.port.tick(f.now,true);
        assert(!f.port.bytes && !f.port.busy() && f.port.lastFault==TypeC::Superseded);
        assert(!f.port.setupTried);
        f.read(0);f.write(kUcsiReset);
        assert(f.port.setupTried);
    }
    {
        // The remote granted short reads but no large TX intent. Never
        // silently truncate a v2 write or consume the one reset on EAGAIN.
        Fake f{};f.version=0x210;
        for(unsigned i=0;i<3;++i){
            f.read(0);f.port.tick(++f.now);
            assert(f.port.bytes==544 && !f.port.waiting);
            assert(f.port.command==(i<2?TypeC::Status:TypeC::PpmReset));
            f.port.queueRc=7;
            f.port.tick(f.now=f.port.deadline);
            assert(f.port.lastFault==TypeC::NotQueued && f.port.lastSize==544 &&
                   f.port.lastRc==7 && !f.port.setupTried);
        }
        f.read(0);f.step(kUcsiReset);f.port.tick(f.now=f.port.deadline);
        assert(f.port.lastFault==TypeC::Deadline && f.port.setupTried);
        f.read(kUcsiCciResetComplete);f.write(kUcsiCmdEnableMin);
        f.port.tick(f.now=f.port.deadline);
        f.read(kUcsiCciCommandComplete);f.write(kUcsiAckCommand);f.read(kUcsiCciAckComplete);
        f.read(0);f.write(kUcsiCmdEnableMin);
        assert(!f.port.configured && f.port.setupRetries==1);
    }
    {
        Fake f{};f.version=0x210;
        f.step();f.reply(kUcsiOpRead,16);
        assert(f.port.lastFault==TypeC::ReadReply && f.port.misses==0);
        for(unsigned i=0;i<2;++i){
            f.read(0);f.write(kUcsiStatus);f.step();f.reply(kUcsiOpRead,16);
            assert(f.port.lastFault==TypeC::ReadReply && f.port.misses==i+1);
        }
        f.read(0);f.write(kUcsiReset);
    }
    {
        Fake f{};f.version=0x210;f.read(kUcsiCciResetComplete);
        f.write(kUcsiCmdEnableMin);f.read(kUcsiCciCommandComplete);
        f.write(kUcsiAckCommand);f.read(kUcsiCciAckComplete);
        f.write(kUcsiGetCapability);
        f.read(kUcsiCciCommandComplete|0x400,ssd);
        f.write(kUcsiAckCommand);f.read(kUcsiCciAckComplete);
        assert(!f.port.configured && f.port.lastFault==TypeC::Setup && f.port.role==Role::Unknown);
        f.status(0,Role::Detached);
    }
    for(unsigned v:{0u,0xffu,0x211u,0xffffu}){
        Fake f{};f.version=v;f.read(0);
        assert(f.port.errors==1 && !f.port.busy());
    }
    puts("HES UCSI .117: 1.1/1.2/2.0/2.1, both ACKs, host, data sink, PD dock, charger, stale and malformed replies OK");
}
