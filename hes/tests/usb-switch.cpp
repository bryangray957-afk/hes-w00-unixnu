// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "../usb/HesWcdSwitch.h"
#include "../usb/HesRepeater.h"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <initializer_list>
using namespace hesusb;
extern "C" const uint8_t hes_usb_repeater_host[10];
struct Serial {
    uint8_t r[256]{};
    unsigned count=0,failure=0,writes=0;
    bool reached=false;
    Serial(){r[0]=2;r[3]=0x61;r[4]=0xd7;r[0x15]=0x53;}
    bool get(uint8_t off,uint8_t &v){
        assert(!off || (r[0]==4 && (off==3 || off==4 || off==0x15)));
        if(++count==failure)return false;
        v=r[off];return true;
    }
    bool put(uint8_t off,uint8_t v){
        assert(!off || (r[0]==4 && (off==3 || off==0x15)));
        if(!off)assert(v<=4);
        else assert(!((v^r[off])&~(off==3?0x18:0x80)));
        ++writes;
        bool success=++count!=failure;
        if(reached || success)r[off]=v;
        return success;
    }
};
struct Eusb {
    uint8_t r[256]{};
    unsigned count=0,failure=0,writes=0;
    bool reached=false;
    Eusb(){
        r[0x46]=r[8]=0x80;r[0xe8]=0x12;r[0xed]=0x20;
        uint8_t defaults[]={1,10,5,6,3,3,0,6,2,2};
        memcpy(r+0x50,defaults,10);
    }
    bool read(uint8_t off,uint8_t &v){
        if(++count==failure)return false;
        v=r[off];return true;
    }
    bool write(uint8_t off,uint8_t v){
        assert((off>=0x50 && off<=0x59) || off==0xe8 || off==0xed);
        if(off>=0xe8)assert((v^r[off])==0x40);
        ++writes;
        bool ok=++count!=failure;
        if(ok || reached)r[off]=v;
        return ok;
    }
};
int main(){
    const auto &profile=hes_usb_repeater_host;
    unsigned n=0,m=0;
    for(unsigned page=0;page<=4;page++){
        WcdSwitch w;Serial bus;bus.r[0]=page;
        const auto before=bus;
        assert(w.apply(bus,true) && w.modified==3 && !w.pageDirty);
        assert(bus.r[0]==page && bus.r[3]==0x79 && bus.r[0x15]==0xd3);
        assert(!w.apply(bus,true) && w.apply(bus,false));
        assert(!w.pending() && !memcmp(before.r,bus.r,sizeof bus.r));
        if(!page)n=bus.count;
    }
    {WcdSwitch w;Serial bus;bus.r[4]=0x28;
     assert(!w.apply(bus,true) && !w.pending() && w.otherMux && bus.r[0]==2 && bus.writes==2);}
    {WcdSwitch w;Serial bus;bus.r[0]=8;assert(!w.apply(bus,true) && !bus.writes);}
    {WcdSwitch w;Serial bus;bus.r[0]=4;bus.r[3]|=0x18;bus.r[0x15]|=0x80;
     assert(w.apply(bus,true) && w.apply(bus,false) && !bus.writes);}
    {WcdSwitch w;Serial bus;assert(w.apply(bus,true));bus.r[3]^=0x20;bus.r[0x15]^=0x10;
     assert(w.apply(bus,false) && bus.r[3]==0x41 && bus.r[0x15]==0x43);}
    {Repeater rep;Eusb bus;const auto before=bus;
     assert(rep.enter(bus,profile) && !memcmp(bus.r+0x50,profile,10));
     assert((bus.r[0xe8]&bus.r[0xed]&64) && !rep.enter(bus,profile));
     assert(rep.restore(bus) && !rep.dirty && !memcmp(before.r,bus.r,sizeof bus.r));
     m=bus.count;}
    for(unsigned off:{8u,0x46u}){Repeater rep;Eusb bus;bus.r[off]=0;
        assert(!rep.enter(bus,profile) && !bus.writes && !rep.dirty);}
    for(bool reached:{false,true}){
        for(unsigned i=1;i<=n;i++){
            WcdSwitch w;Serial bus;const auto before=bus;bus.failure=i;bus.reached=reached;
            bool up=w.apply(bus,true),down=w.apply(bus,false);assert(!up || !down);
            assert(w.apply(bus,false) && !w.pending() && !memcmp(before.r,bus.r,sizeof bus.r));
        }
        for(unsigned i=1;i<=m;i++){
            Repeater rep;Eusb bus;const auto before=bus;bus.failure=i;bus.reached=reached;
            bool up=rep.enter(bus,profile),down=rep.restore(bus);assert(!up || !down);
            assert(rep.restore(bus) && !rep.dirty && !memcmp(before.r,bus.r,sizeof bus.r));
        }
    }
    printf("HES OTG WCD939x and PMIH010x, %u interrupted transfers including late writes OK\n",2*(n+m));
}
