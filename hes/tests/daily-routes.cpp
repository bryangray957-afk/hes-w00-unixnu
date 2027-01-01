#include <cassert>
#include <initializer_list>
#include <cstdio>
#include "../package/HesTouchStage.h"
#include "../ufs/canoe_routes.h"
#include "IcelandSmmuBypass.h"
using Ledger=hes::ServiceRoutes;

namespace {
unsigned regs[0xd1000/4],writes;
hesufs::Inventory base,usb;
Ledger ledger;
bool connected,denyMatch;
unsigned rd(unsigned off){assert(!(off&3) && off<sizeof regs);return regs[off/4];}
void wr(unsigned off,unsigned value){
    assert(!(off&3) && off<sizeof regs);
    if(off>=0x800 && off<0x1000){
        assert((ledger.revision()&1) && ((off&0x3ff)/4)>=6);
        if(denyMatch && off<0xc00)return;
    }
    regs[off/4]=value;
    writes++;
}
unsigned get(void *,unsigned off){return rd(off);}
void put(void *,unsigned off,unsigned v){wr(off,v);}
const smmu_io io={nullptr,get,put};
void load(bool online){
    connected=online;
    base={};usb={};ledger={};writes=0;
    for(unsigned &v:regs)v=0;
    regs[0]=0x002d0406;
    regs[0x20/4]=0x4c017e74;
    regs[0x24/4]=0x60000051;
    regs[0x28/4]=0x5211;
    regs[512]=0x80000060;
    regs[514]=0x80002000;
    regs[770]=2;
    regs[515]=0x40;regs[771]=0x20003;
    regs[518]=0x123; // disabled firmware reservation
    regs[775]=0x20007;
    assert(base.inspect(rd,true).valid==2);
    if(online){
        regs[515]=0x80000040;regs[771]=3;
        usb=base;usb.match[3]=0x80000040;usb.route[3]=3;
    }
}
void audit(){
    auto &expected=connected?usb:base;
    hesufs::CanoeRoutes stamp;
    assert(stamp.audit(expected,rd,connected));
    assert(!stamp.poisoned && expected.serviceVersion==ledger.revision());
    assert(rd(0x80c)==(connected?0x80000040:0x40) && rd(0xc0c)==(connected?3:0x20003));
    assert(rd(0x818)==0x123);
}
void touch(){
    auto &inv=connected?usb:base;
    hesufs::TouchRoutes p;
    assert(inv.chooseTouch(p,true,rd) && p.gpi==4 && p.qup==5);
    base.pinGpi(p);
    if(connected)usb.pinGpi(p);
    regs[516]=base.match[4];regs[772]=4;
    regs[517]=base.match[5];regs[773]=4;
    audit();
}
}
extern "C" bool hes_service_route(unsigned slot,unsigned match,unsigned bank,bool reuse,bool remove){
    return ledger.change(base,connected?&usb:nullptr,slot,match,bank,reuse,remove,rd,wr);
}
int main(){
    for(unsigned i=1;i<7;i++)assert(!hes::touchReleasedRails(i,60000));
    assert(!hes::touchReleasedRails(7,999) && hes::touchReleasedRails(7,1000));
    for(unsigned i:{8u,9u,0x86u,0x87u})assert(hes::touchReleasedRails(i,0));
    // Reproduce the former census failure independently of the early rail race.
    load(false);
    regs[519]=Ledger::wlanMatch;regs[775]=80;
    assert(base.comparePinned(rd).changed==1);
    for(unsigned mode=0;mode<4;mode++){
        load(mode&1);
        audit();
        if(mode&2)touch();
        smmu_plan wlan{};
        for(auto match:Ledger::ids){
            auto sid=uint16_t(match&0x7fff),mask=uint16_t((match>>16)&0x7fff);
            auto p=smmu_plan_bypass_masked(&io,sid,mask,0xafd00000,0x70000);
            assert(!p.error && p.slot>=7 && p.slot<116 && !p.reuse);
            if(match==Ledger::wlanMatch){wlan=p;assert(p.slot==7);}
            assert(!smmu_configure_bypass_masked(&io,&p,sid,mask));
            audit();
            unsigned old=writes;
            auto again=smmu_plan_bypass_masked(&io,sid,mask,0xafd00000,0x70000);
            assert(again.reuse && !smmu_configure_bypass_masked(&io,&again,sid,mask));
            assert(old==writes);
        }
        if(!(mode&2))touch();
        assert(base.services==9 && base.gpi==2);
        unsigned old=writes;
        for(unsigned i:{0u,1u,2u,3u,4u,5u,6u,116u,~0u})
            assert(!hes_service_route(i,Ledger::wlanMatch,80,false,true));
        assert(!hes_service_route(7,0x80001400,80,false,true));
        assert(!hes_service_route(7,Ledger::wlanMatch,4,false,true));
        assert(!hes_service_route(8,Ledger::ids[1],80,false,true));
        assert(old==writes);
        auto &inv=connected?usb:base;
        regs[775]=3;
        assert(inv.comparePinned(rd).changed && !hes_service_route(7,Ledger::wlanMatch,80,false,true));
        regs[775]=80;regs[519]=0;
        assert(inv.comparePinned(rd).changed);
        regs[519]=Ledger::wlanMatch;
        smmu_teardown_bypass(&io,&wlan);
        assert(regs[519]==0 && regs[775]==0x20007 && base.services==8);
        audit();
        regs[612]=0x80001100;
        assert(inv.comparePinned(rd).changed);
    }
    // Exercise the translating Iris domain with and without an active USB
    // lease. Simulate rejection of each SMR/S2CR write after earlier slots
    // have already succeeded. All previous FAULT targets must survive.
    for(bool online:{false,true})for(unsigned deny=0;deny<=8;deny++){
        load(online);
        touch();
        bool running=false;
        unsigned slots[Ledger::streams]{},seq=0;
        for(unsigned i=112;i<116;i++)regs[768+i]=0x20000|(i-110);
        auto program=[&](unsigned cb,bool enable){
            assert(cb==79 && (ledger.revision()&1));
            running=enable;
            return true;
        };
        auto write=[&](unsigned off,unsigned value){
            if(++seq!=deny)wr(off,value);
        };
        auto add=[&](){return ledger.attachVideo(base,online?&usb:nullptr,slots,rd,write,program);};
        assert(add()==!deny && running==!deny);
        assert(base.video==(deny?0u:4u) && (!online || usb.video==base.video));
        for(unsigned k=0;k<4;k++){
            unsigned s=slots[k];
            assert(s==115-k && regs[512+s]==(deny?0u:Ledger::videoIds[k]));
            assert(regs[768+s]==(deny?(0x20000u|(s-110)):79u));
        }
        audit();
        if(!deny){
            assert(!add());
            assert(hes_service_route(7,Ledger::wlanMatch,80,false,false));
            audit();
            assert(hes_service_route(7,Ledger::wlanMatch,80,false,true));
            audit();
        }
    }
    for(unsigned foreign:{0x80001940u,0x80011942u,0x80001a20u,0x80000303u}){
        load(false);
        base.match[9]=regs[521]=foreign;
        base.route[9]=regs[777]=foreign==0x80000303u?79u:80u;
        unsigned slots[4]{};
        assert(!ledger.attachVideo(base,nullptr,slots,rd,wr,[](unsigned,bool){assert(false);return true;}));
        assert(!writes && ledger.revision()==0);
    }
    load(false);
    denyMatch=true;
    auto p=smmu_plan_bypass_masked(&io,0x1400,1,0xb0000000,0x8000000);
    assert(smmu_configure_bypass_masked(&io,&p,0x1400,1));
    assert(!base.services && !regs[519] && regs[775]==0x20007);
    audit();
    puts("HES Goodix gate, 9 service routes, USB on/off, release and foreign changes OK");
}
