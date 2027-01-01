// SPDX-License-Identifier: BSD-2-Clause-Patent
#define HES_USB_DUAL_ROLE 1
#include "../usb/command163.h"
#include <cassert>
#include <cstdio>
#include <initializer_list>
using namespace hesusb;
struct Port {
    Trb162::Page transfer{};
    uint16_t vid=0x1d6b,pid=0x0099;
    uint32_t cmd[2]{};
    unsigned stalls=0;
    uint32_t words[10]={};
    Report154 report{words,243};
    void waitOneUs(){}
    bool readCmd(unsigned ep,uint32_t &v){v=cmd[ep];return true;}
    bool writeParam(unsigned,unsigned,unsigned){return true;}
    bool writeCmd(unsigned ep,uint32_t v){
        if(v==0x404){assert(!ep);cmd[ep]=4;++stalls;return true;}
        assert(v==0x406);
        cmd[ep]=6|(ep<<16);
        return true;
    }
};
struct Closing : Port {
    Closing &port=*this;
    alignas(4096) uint32_t ring[1024]{};
    unsigned bytes=0,ms=0,ended=0,ep=99;
    bool complete=false,owner=true;
    unsigned disconnect=0,dropPolls=0;
    bool current(){return owner;}
    unsigned pending(){return bytes;}
    bool consume(unsigned n){assert(n==bytes);bytes=0;return true;}
    bool waitUs(unsigned n){
        if(n==20000){
            assert(++dropPolls<=99);
            if(dropPolls==disconnect){assert(!bytes);bytes=4;ring[0]=1;}
            return true;
        }
        assert(n==1000 && ++ms<=500);
        if(complete && ms==1){
            assert(!bytes && (transfer.ctrl&1));
            transfer.ctrl=transfer.ctrl&~1u;transfer.size=0;
            bytes=4;ring[2]=0x40;
        }
        return true;
    }
    bool command(unsigned d,unsigned op,unsigned a,unsigned b){
        assert(!a && !b && !ended && !stalls);
        ep=d;ended=op|0x400;
        return true;
    }
};
static void closeControl(){
    for(unsigned after:{1u,9u,99u,0u}){
        Closing io;Command163 cmd(true);
        EventRing events{};Control160 c{};
        io.disconnect=after;
        assert(cmd.connect(io) && cmd.shutdown(io,events,io.ring,c,true));
        assert(io.dropPolls==(after?after:99) && !io.ms && !io.ended && !io.stalls);
        assert(!io.bytes && events.position()==(after?4u:0u));
    }
    for(unsigned mode=0;mode<9;++mode){
        Command163 cmd(true);
        Closing io;
        Control160 c{};
        EventRing events{};
        assert(c.negotiate(5));
        c.address=7;
        assert(cmd.connect(io));
        auto close=[&](){return cmd.shutdown(io,events,io.ring,c);};
        assert(close() && !io.ms && !io.ended && !io.stalls);
        auto &p=io.transfer;
        if(mode==1){p.bytes[1]=0x30;p.bytes[6]=6;}
        else {p.bytes[0]=0x80;p.bytes[1]=6;p.bytes[3]=1;p.bytes[6]=18;}
        bool done=false;
        p.ctrl=p.ctrl&~1u;p.size=0;
        assert(cmd.event(io,0x40,c,done,true) && (p.ctrl&1));
        if(mode==2 || mode==3){
            io.bytes=4;io.ring[0]=mode==2?1:0x101;
            assert(close() && !io.bytes && !io.ms && !io.ended && !io.stalls);
        }else if(mode==4){
            p.ctrl=p.ctrl&~1u;p.size=0;
            io.bytes=8;io.ring[0]=0x42;io.ring[1]=0x20c0;
            io.complete=true;
            assert(close() && !io.bytes && io.ms==1 && !io.ended && !io.stalls);
            assert(events.position()==12 && cmd.waitingSetup());
        }else if(mode==5 || mode==6){
            if(mode==5)io.owner=false;else io.bytes=4097;
            assert(!close() && !io.ms && !io.ended && !io.stalls);
        }else if(mode==7 || mode==8){
            p.ctrl=p.ctrl&~1u;p.size=0;
            if(mode==7){io.bytes=4;io.ring[0]=0x42;}
            assert(close() && !io.bytes && io.ms==500 && !io.ended && io.stalls==1);
        }else{
            assert(close() && io.ms==500 && io.stalls==1);
            assert(io.ep==(mode?0u:1u) && io.ended==(mode?0x508u:0x10508u));
        }
    }
    puts("HES .117 EP0 idle, IN/OUT timeout, disconnect, reset, status completion and lease checks OK");
}
int main(){
    closeControl();
    for(unsigned s:{0u,1u,4u,5u}){
        Control160 ctrl{};
        assert(ctrl.negotiate(s));
        const bool ss=s>=4;
        assert(ctrl.super()==ss);
        auto get=[&](uint8_t desc,uint8_t len=255){
            uint8_t setup[8]={0x80,6,0,desc,0,0,len,0};
            return ctrl.setup(setup,8,0x12ab,0x3456,nullptr);
        };
        auto dev=get(1),cfg=get(2),bos=get(15);
        assert(dev.size==18 && dev.bytes[7]==(ss?9:64));
        assert(get(1,8).size==8 && dev.bytes[3]==(ss?3:2));
        assert(cfg.size==18 && cfg.bytes[8]==(ss?12:50));
        assert(get(6).size==(ss?0:10) && get(7).size==(ss?0:18));
        if(ss){
            assert(bos.size==(s==5?42:22) && bos.bytes[2]==bos.size);
            assert(get(15,5).size==5 && get(15,5).bytes[2]==bos.size);
            unsigned offset=5;
            for(unsigned i=0;i<bos.bytes[4];i++){
                assert(offset<bos.size && bos.bytes[offset+1]==16);
                offset+=bos.bytes[offset];
            }
            assert(offset==bos.size);
        }else assert(bos.action==Control160::stall);
    }
    for(unsigned i:{2u,3u,6u,7u}){Control160 c;assert(!c.negotiate(i));}
    for(unsigned n:{6u,5u,7u,512u}){
        Control160 c{};
        Port io;
        assert(c.negotiate(5));
        c.address=7;
        Command163 cmd(true);
        assert(cmd.connect(io));
        auto &p=io.transfer;
        auto done=[&](unsigned ep,unsigned residual=0){
            bool delivered=false;
            p.ctrl=p.ctrl&~1u;p.size=residual;
            return cmd.event(io,0x40|(ep<<1),c,delivered,true);
        };
        p.bytes[1]=0x30;p.bytes[6]=6;
        assert(done(0) && p.size==512 && ((p.ctrl>>4)&63)==5);
        bool ok=done(0,512-n);
        assert(ok==(n==6));
        if(ok){
            bool delivered=false;
            assert(cmd.event(io,0x20c2,c,delivered,true));
            assert(p.size==0 && ((p.ctrl>>4)&63)==4);
            assert(done(1) && cmd.waitingSetup());
            p.bytes[0]=0x80;p.bytes[1]=6;p.bytes[3]=6;p.bytes[6]=10;
            assert(done(0) && io.stalls==1 && cmd.waitingSetup());
            p.bytes[0]=0x80;p.bytes[1]=6;p.bytes[3]=1;p.bytes[6]=18;
            assert(done(0) && p.size==18 && p.bytes[7]==9);
        }
    }
    puts("HES UDC FS/HS/SS/SSP, BOS, SET_SEL residuals, 3-stage status, STALL recovery OK");
}
