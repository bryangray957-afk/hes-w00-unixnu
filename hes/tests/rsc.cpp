// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "../daily/HesRsc.h"
#include <cassert>
#include <cstdio>
using namespace hes::rsc;
struct Bus {
    Active state{};
    unsigned r[0x1000/4]{},writes=0,triggers=0,delays=0,clears=0;
    bool timeout=false,irq=false;
    unsigned floor=0,stored=0,reads=0,change=0;
    bool badReply=false,noEffect=false;
    Bus(){
        r[0]=0x40300;
        r[(base+0x28)/4]=1;
        r[base/4]=6; // DSP + unrelated bit
        r[(base+4)/4]=2;
    }
    unsigned read(unsigned off){return r[off/4];}
    void write(unsigned off,unsigned v){
        assert(off>=base && off<base+0x70);
        ++writes;
        if(off==base+8){
            assert(v==1);++clears;r[(base+4)/4]&=~v;return;
        }
        if((off==base+0x24 || off==base+0x2c) && !v){
            r[(base+0x40)/4]=0;
            r[(base+0x44)/4]=~0u;
        }
        r[off/4]=v;
        if(off==base+0x24 && (v&(1u<<24))){
            assert(state.busy && !state.ack && read(base)==7);
            assert(read(base+0x20)==read(base+0x2c));
            const auto msg=read(base+0x34);
            if(msg==0x108 || msg==0x104){
                assert(msg==(r[0]>=0x40500?0x104u:0x108u) && !read(base+0x3c));
                if(++reads==2 && change)floor=change;
                r[(base+0x40)/4]=badReply?0u:0x10000u;
                r[(base+0x44)/4]=floor;
            }else{
                assert(msg==0x10108);++stored;
                if(!noEffect)floor=read(base+0x3c);
            }
            ++triggers;
            r[(base+0x28)/4]=0;
            if(!timeout)respond();
        }
    }
    void respond(){
        r[(base+4)/4]|=1;
        if(irq){state.service(*this);state.service(*this);}
        r[(base+0x28)/4]=1;
    }
    void delay(){++delays;}
    void arm(Active &a,bool on){a.ack=0;a.busy=on;}
    bool completed(Active &a){a.service(*this);return a.ack;}
    bool issue(unsigned n=1){
        const unsigned a[]={0x1230,0x1234},v[]={1800,1};
        return state.vote(*this,a,v,n);
    }
};
int main(){
    for(unsigned i=0;i<5;i++){
        Bus b;
        if(i==0)b.r[(base+4)/4]|=1;
        if(i==1)b.r[(base+0x2c)/4]=1;
        if(i==2)b.r[(base+0x28)/4]=0;
        if(i==3)b.r[0]=~0u;
        if(i==4)b.r[(base+0x24)/4]=1u<<24;
        b.state.service(b);
        assert(!b.issue() && !b.writes && !b.state.busy);
    }
    for(unsigned i=0;i<2;i++){
        Bus b;b.irq=i;
        assert(b.issue(2) && b.triggers==1 && !b.state.count && !b.state.busy);
        assert(b.read(base)==6 && b.read(base+4)==2 && b.clears==2);
        b.timeout=true;
        assert(!b.issue() && b.state.busy && b.triggers==2 && b.read(base+0x2c)==1);
        const unsigned writes=b.writes;
        assert(!b.issue() && b.writes==writes);
        b.respond();b.timeout=false;
        b.r[(base+0x38)/4]^=4;
        assert(!b.issue() && b.triggers==2 && b.read(base+0x2c)==1);
        b.r[(base+0x38)/4]^=4;
        assert(b.issue() && !b.state.busy && b.triggers==3 && b.read(base+4)==2);
        b.r[base/4]=5;
        assert(Active::enable(b,2) && b.read(base)==7 && b.issue() && b.read(base)==7);
    }
    using K=HesRscKind;using R=HesRscResult;
    for(unsigned i=0;i<2;i++){
        Bus b;
        if(i){b.r[0]=0x40500;b.irq=true;}
        auto vote=[&](K kind,unsigned req){return b.state.raise(b,0x1234,req,kind);};
        assert(vote(K::Level,3)==R::Inherited && !b.stored);
        b.floor=5;assert(vote(K::Level,3)==R::Satisfied && !b.stored);
        assert(vote(K::Level,8)==R::Satisfied && b.stored==1 && b.floor==8);
        b.floor=3;assert(vote(K::Level,4)==R::Satisfied && b.floor==8);
        b.floor=0;assert(vote(K::Level,5)==R::Inherited && b.stored==2);
        assert(vote(K::Bandwidth,2)==R::Error);
        b.floor=0x60000002u;
        assert(b.state.raise(b,0x1240,1,K::EnableMask)==R::Satisfied && b.floor==0x60000003u);
        b.floor=0x60000000u|(3000u<<14)|2u;
        assert(b.state.raise(b,0x1250,(1024u<<14)|100u,K::Bandwidth)==R::Satisfied);
        assert(b.floor==(0x60000000u|(3000u<<14)|100u));
        b.badReply=true;assert(vote(K::Level,4)==R::Error);
        b.badReply=false;b.noEffect=true;b.floor=3;
        assert(vote(K::Level,9)==R::Error && b.floor==3);
        b.timeout=true;assert(vote(K::Level,10)==R::Error && b.state.busy);
    }
    Bus capture;
    unsigned addr=0x1234,zero=0,out=42;
    capture.floor=9;
    assert(capture.state.vote(capture,&addr,&zero,1,&out) && out==9 &&
           !capture.read(base+0x40) && capture.read(base+0x44)==~0u);
    capture.badReply=true;
    assert(!capture.state.vote(capture,&addr,&zero,1,&out) && out==9 &&
           !capture.state.count && !capture.state.busy);
    Bus raced;
    raced.floor=2;raced.change=11;
    assert(raced.state.raise(raced,0x1234,7,K::Level)==R::Inherited && !raced.stored);
    puts("HES shared levels, independent x/y floors, mask union and unreadable votes OK");
    puts("HES DRV2 TCS0: polling, shared IRQ, busy, timeout, late completion and changed owner OK");
}
