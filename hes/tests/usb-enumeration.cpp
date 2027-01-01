// SPDX-License-Identifier: BSD-2-Clause-Patent
#define HES_USB_DUAL_ROLE 1
#define HES_USB_BULK 1
#include "../usb/HesSetupReset.h"
#include <cassert>
#include <cstdio>
#include <initializer_list>
using namespace hesusb;
struct Port {
    Trb162::Page transfer{};
    unsigned d[524]{},ring[1024]{};
    unsigned posts=0,checks=0,lose=~0u,barriers=0;
    unsigned words[10]{};
    Report154 report{words,243};
    uint16_t vid=0x1209,pid=1;
    Port(){d[448]=0x800005;d[456]=3;}
    bool current(){return ++checks<lose;}
    void sync(){++barriers;}
    bool readCmd(unsigned e,uint32_t &v){v=d[515+4*e];return true;}
    bool writeParam(unsigned,unsigned,unsigned){return true;}
    bool writeCmd(unsigned e,uint32_t cmd){
        assert(e<=1 && (cmd==0x406 || cmd==0x404));
        d[515+4*e]=(cmd&15)|(e<<16);
        if(cmd==0x406)++posts;
        return true;
    }
    void waitOneUs(){assert(false);}
    bool finish(Command163 &q,Control160 &c,unsigned ep){
        transfer.ctrl=transfer.ctrl&~1u;transfer.size=0;
        bool done=false;
        return q.event(*this,0x40|(ep<<1),c,done,true)&&!done;
    }
};
int main(){
    // Qs8sRT: repeated SS CONNECT_DONE followed by a host reset, no detach.
    for(unsigned speed:{4u,5u}){
        Port io;Control160 c;Command163 q(true);SetupReset s;
        assert(s.prepare(io,q,5)&&io.posts==1);
        for(unsigned i=0;i<8;++i){
            assert(c.negotiate(speed)&&s.connect(io,q));
            if(i==3){c.address=81;io.d[448]|=81u<<3;}
            assert(s.retain(io,q,c,0x101,false,io.ring,0,0));
            assert(io.posts==1 && q.waitingSetup() && io.d[448]==0x800005 && io.transfer.size==8);
            c.reset();
        }
        assert(s.count()==8 && io.barriers==1 && !s.retain(io,q,c,0x101,false,nullptr,0,0));
        assert(!q.cancel() && q.error==Command163::reset);
    }
    for(unsigned m=0;m<25;++m){
        Port io;Control160 c;Command163 q(true);SetupReset s;
        assert(s.prepare(io,q,5) && s.connect(io,q) && c.negotiate(4));
        auto &p=io.transfer;
        if(m==0)io.lose=io.checks+1;
        if(m==1)io.lose=io.checks+2;
        if(m==2)c.config=1;
        if(m==3)c.pending=Control160::setAddress;
        if(m==4)io.d[456]=15;
        if(m==5)io.d[515]|=0x400;
        if(m==6)io.d[519]|=0x400;
        if(m==7)io.d[448]=0;
        if(m==8)io.d[448]|=8;
        if(m==9)p.lo=0;
        if(m==10)p.hi=1;
        if(m==11)p.size=7;
        if(m==12)p.ctrl=0xc52;
        if(m==13)c.bulk.alt=1;
        if(m==14)c.bulk.pending=BulkControl::select;
        if(m==15)p.bulk[1].ctrl=1;
        if(m==16)p.bulk[0].ctrl=1;
        if(m==17)c.bulk.halted=1;
        if(m==18 || m==19){
            p.bytes[0]=0x80;p.bytes[1]=6;p.bytes[3]=1;p.bytes[6]=18;
            assert(io.finish(q,c,0)&&c.lastStandard==0x800601);
            if(m==19)assert(io.finish(q,c,1));
        }
        if(m>=22){p.ctrl=0xc22;p.size=0;io.ring[0]=0x201;io.ring[1]=m==22?0x42:0x40;}
        auto before=io.posts;
        assert(!s.retain(io,q,c,m==20?1:0x101,m==21,io.ring,0,m==22?2:m==23?1:0));
        assert(!s.count() && before==io.posts && !io.barriers);
        assert(!q.cancel());
    }
    // DMA already finished in a single wrapped batch: RESET, CONNECT_DONE,
    // XferComplete SETUP, then transfer the SS device descriptor exactly once.
    for(unsigned pos:{0u,88u,1023u,1024u}){
        Port io;Control160 c;Command163 q(true);SetupReset s;
        assert(s.prepare(io,q,5));
        io.ring[pos&1023]=0x201;io.ring[(pos+1)&1023]=0x40;
        auto &p=io.transfer;
        p.ctrl=0xc22;p.size=0;p.bytes[0]=0x80;p.bytes[1]=6;p.bytes[3]=1;p.bytes[6]=18;
        assert(s.retain(io,q,c,0x101,false,io.ring,pos,2));
        c.reset();
        assert(c.negotiate(4)&&s.connect(io,q)&&io.posts==1);
        bool done=false;
        assert(q.event(io,0x40,c,done,true)&&!done&&p.size==18&&p.bytes[7]==9);
        assert(io.posts==2 && io.finish(q,c,1));
        assert(q.event(io,0x20c0,c,done,true) && io.finish(q,c,0));
        assert(q.waitingSetup()&&io.posts==4);
    }
    Port io;Control160 c;Command163 q(true);SetupReset s;
    assert(s.prepare(io,q,0)&&!io.posts && s.connect(io,q) && io.posts==1);
    assert(!s.retain(io,q,c,0x101,false,io.ring,0,0));
    puts("HES SS reset/reconnect, address clear, wrapped SETUP completion, unsafe DMA refusal and HS fallback OK");
}
