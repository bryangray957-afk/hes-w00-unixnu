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
    uint8_t page=2,r[0x500]{};
    unsigned count=0,failure=0,writes=0,delays=0;
    bool reached=false,waking=false,trace=false;
    Serial(){
        r[0x403]=0xe0;r[0x404]=0xd7;r[0x415]=0x53;r[0x419]=0x15;
        r[2]=r[0x2c]=0x22;r[0x1f]=r[0x22]=0x80;
    }
    void pause(unsigned us){
        assert(us==10000);
        if(trace)printf("sleep %u\n",us);
        ++delays;waking=false;
    }
    static unsigned mask(unsigned reg){
        switch(reg){
            case 0x002:case 0x02c:return 0x20;
            case 0x01f:case 0x022:return 1;
            case 0x419:return 0x10;
            case 0x403:return 0x18;
            case 0x415:return 0x80;
            default:return 0;
        }
    }
    bool get(uint8_t off,uint8_t &v){
        assert(!waking);
        unsigned reg=page*256+off;
        assert(!off || mask(reg) || reg==0x404);
        if(++count==failure)return false;
        v=off?r[reg]:page;return true;
    }
    bool put(uint8_t off,uint8_t v){
        assert(!waking);
        ++writes;
        bool success=++count!=failure;
        if(!off){
            assert(v<=4);
            if(reached || success)page=v;
        }else{
            unsigned reg=page*256+off,bits=mask(reg);
            assert(bits && !((v^r[reg])&~bits));
            if(trace)printf("set %u %u %u\n",reg,bits,v&bits);
            if(reached || success){
                r[reg]=v;
                if(reg==0x419 && !(v&0x10))waking=true;
            }
        }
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
int main(int argc,char **argv){
    if(argc==2 && !strcmp(argv[1],"--stock")){
        for(bool asleep:{false,true}){
            Serial bus;WcdSwitch w;bus.trace=true;
            if(!asleep)bus.r[0x419]&=~0x10;
            assert(w.apply(bus,true) && bus.delays==asleep);
        }
        return 0;
    }
    assert(argc==1);
    const auto &profile=hes_usb_repeater_host;
    unsigned n=0,m=0;
    for(unsigned page=0;page<=4;page++){
        WcdSwitch w;Serial bus;bus.page=page;
        const auto before=bus;
        assert(w.apply(bus,true) && w.count==7 && !w.restorePage && bus.delays==1);
        assert(bus.page==page && bus.r[0x403]==0xf8 && bus.r[0x415]==0xd3);
        assert(!w.apply(bus,true) && w.apply(bus,false));
        assert(!w.pending() && before.page==bus.page && !memcmp(before.r,bus.r,sizeof bus.r));
        if(!page)n=bus.count;
    }
    for(unsigned i=0;i<6;i++){
        WcdSwitch w;Serial bus;
        if(!i)bus.r[0x404]=0x28; // charger
        else if(i<4)bus.r[0x403]|=1u<<(i-1); // audio
        else if(i==4)bus.r[0x403]&=~0x80; // disabled
        else bus.r[0x415]=0x7f;
        const auto before=bus;
        assert(!w.apply(bus,true) && !w.pending() && w.otherMux==(i!=5));
        assert(bus.page==2 && bus.writes==2 && !memcmp(before.r,bus.r,sizeof bus.r));
    }
    {WcdSwitch w;Serial bus;bus.page=8;assert(!w.apply(bus,true) && !bus.writes);}
    {WcdSwitch w;Serial bus;bus.page=4;bus.r[0x403]|=0x18;bus.r[0x415]|=0x80;
     bus.r[0x419]&=~0x10;bus.r[2]=bus.r[0x2c]=0;bus.r[0x1f]=bus.r[0x22]=1;
     const auto before=bus;
     assert(w.apply(bus,true) && !w.pending() && w.apply(bus,false) && !bus.delays);
     assert(bus.page==4 && !memcmp(before.r,bus.r,sizeof bus.r));}
    {WcdSwitch w;Serial bus;assert(w.apply(bus,true));bus.r[0x403]^=0x20;bus.r[0x415]^=0x10;
     assert(w.apply(bus,false) && bus.r[0x403]==0xc0 && bus.r[0x415]==0x43);}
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
            assert(w.apply(bus,false) && !w.pending() && before.page==bus.page && !memcmp(before.r,bus.r,sizeof bus.r));
        }
        for(unsigned i=1;i<=m;i++){
            Repeater rep;Eusb bus;const auto before=bus;bus.failure=i;bus.reached=reached;
            bool up=rep.enter(bus,profile),down=rep.restore(bus);assert(!up || !down);
            assert(rep.restore(bus) && !rep.dirty && !memcmp(before.r,bus.r,sizeof bus.r));
        }
    }
    printf("HES OTG WCD939x and PMIH010x, %u interrupted transfers including late writes OK\n",2*(n+m));
}
