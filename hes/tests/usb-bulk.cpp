// SPDX-License-Identifier: BSD-2-Clause-Patent
#define HES_USB_DUAL_ROLE 1
#define HES_USB_BULK 1
#include "HesBulk.h"
#include "xdci_setup243.h"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <initializer_list>
using namespace hesusb;
struct Pages {
    static inline unsigned fault=0,live=0;
    alignas(16384) static inline uint8_t mem[16384+BulkPages::bytes];
    static uint8_t *alloc(size_t n){
        if(fault==1 && n==BulkPages::bytes)return nullptr;
        assert(n==BulkPages::bytes || n==16384 || n==8192);
        unsigned bit=n==16384?1:2;
        assert(!(live&bit));live|=bit;
        return mem+(bit==1?0:16384);
    }
    static void release(uint8_t *p,size_t n){
        unsigned bit=n==16384?1:2;
        assert((live&bit) && p==mem+(bit==1?0:16384));live&=~bit;
        if(bit==2)for(unsigned i=0;i<n;i++)assert(!p[i]);
    }
    static uint64_t translate(uint8_t *p){
        auto delta=uint64_t(p-mem);
        if(fault==2 && (delta>>12)==9)delta-=4096;
        if(fault==3 && (delta>>12)==11)delta-=6*4096;
        return 0x8c1000000ULL+(delta>>12)*0x6000+(delta&4095);
    }
};
struct Lease {
    unsigned seen=0;
    bool attached=false;
    uintptr_t owner(){return 3;}
    uint64_t epoch(){return 15;}
    bool held(uintptr_t id,uint64_t v){return id==3 && v==15;}
    bool available(uintptr_t id,uint64_t v,uint64_t pa){
        assert(held(id,v) && pa>=0x8c1000000ULL);++seen;
        return Pages::fault!=4 || seen!=3;
    }
    bool attach(uintptr_t id,uint64_t v,uint64_t pa){
        assert(held(id,v) && pa==Pages::translate(Pages::mem));
        assert(seen==(Pages::fault==1?6:22));
        attached=true;
        auto table=(uint64_t *)(Pages::mem+3*4096);
        for(unsigned i=0;i<512;i++){
            bool mapped=i<2 || (i>=4 && i<20 && Pages::fault!=1);
            assert(table[i]==(mapped?(Pages::translate(Pages::mem+16384+4096*i)|0x0060000000000f47ULL):0));
        }
        if(Pages::fault==5)table[2]=table[4];
        if(Pages::fault==6)table[4]^=1u<<6;
        if(Pages::fault==7)table[20]=table[19];
        return true;
    }
    bool current(uintptr_t id,uint64_t v,uint64_t root){
        return held(id,v) && root==Pages::translate(Pages::mem);
    }
    bool haltDetachInvalidate(uintptr_t id,uint64_t v,uint64_t root){
        assert(attached && current(id,v,root));
        return Pages::fault!=8;
    }
};
static void pages(){
    for(unsigned k=0;k<=8;k++){
        Pages::fault=k;
        Lease lease;
        SetupDomain243<Pages,true> d;
        XdciSetup243::Descriptor native{XdciSetup243::io.setup,8,0xc23};
        XdciSetup243::Addresses out{};
        bool ok=d.start(lease,native,out);
        assert(ok==(k==0 || k==1 || k==8));
        if(ok)assert(d.control(lease,[&](auto *,auto &,auto check){
            assert(check());
            auto p=d.payload();
            if(k==1)assert(!p);else{
                assert(p==Pages::mem+32768);
                memset(p,0x6e,2*HES_BULK_BLOCK);
            }
            return 1u;
        })==1);
        if(k==8){assert(!d.stop(lease) && Pages::live==3);Pages::fault=0;}
        assert(d.stop(lease) && !Pages::live);
    }
}
static auto request(Control160 &c,unsigned req,unsigned value,unsigned index,unsigned n){
    uint8_t bytes[8]={uint8_t(req>>8),uint8_t(req),uint8_t(value),uint8_t(value>>8),
                      uint8_t(index),uint8_t(index>>8),uint8_t(n),uint8_t(n>>8)};
    return c.setup(bytes,sizeof bytes,0x1209,1,nullptr);
}
static void descriptors(unsigned s){
    Control160 c;
    assert(c.negotiate(s));
    assert(request(c,0x8006,0x200,0,96).size==18);
    c.bulk.offered=true;
    for(unsigned type:{2u,7u}){
        auto f=request(c,0x8006,type<<8,0,96);
        if(s>=4 && type==7){assert(f.action==Control160::stall);continue;}
        unsigned mps=BulkControl::packet(type==2?s:!s);
        assert(f.size==(s>=4?53:41) && f.bytes[1]==type && f.bytes[2]==f.size);
        assert(f.bytes[4]==1 && f.bytes[12]==0 && f.bytes[13]==0);
        assert(f.bytes[20]==0 && f.bytes[21]==1 && f.bytes[22]==2);
        for(unsigned i=0;i<2;i++){
            auto p=f.bytes+27+(s>=4?13:7)*i;
            assert(p[0]==7 && p[1]==5 && p[2]==(1+i*128) && p[3]==2);
            assert((p[4]+256u*p[5])==mps && !p[6]);
            if(s>=4)assert(p[7]==6 && p[8]==48 && p[9]==0);
        }
        for(unsigned n=0;n<=96;n++){
            auto cut=request(c,0x8006,type<<8,0,n);
            assert(cut.size==(n>f.size?f.size:n) && !memcmp(cut.bytes,f.bytes,cut.size));
        }
    }
    assert(request(c,0x10b,1,0,0).action==Control160::stall);
    c.config=1;c.address=4;
    assert(request(c,0x10b,1,0,0).action==Control160::status);
    c.complete(false);
    assert(!c.bulk.alt && !c.bulk.revision);
    for(unsigned i:{2u,256u,65535u})assert(request(c,0x10b,i,0,0).action==Control160::stall);
    assert(request(c,0x10b,1,1,0).action==Control160::stall);
    assert(request(c,0x8200,0,1,2).action==Control160::stall);
    assert(request(c,0x10b,1,0,0).action==Control160::status);
    c.complete(true);assert(c.bulk.alt==1 && c.bulk.revision==1);
    assert(request(c,0x810a,0,0,1).bytes[0]==1);
    for(unsigned i:{1u,0x81u}){
        assert(request(c,0x203,0,i,0).action==Control160::status);
        c.complete(true);assert(request(c,0x8200,0,i,2).bytes[0]==1);
        assert(request(c,0x201,0,i,0).action==Control160::status);
        c.complete(true);assert(request(c,0x8200,0,i,2).bytes[0]==0);
    }
    assert(request(c,9,0,0,0).action==Control160::status);
    c.complete(true);assert(!c.bulk.alt && !c.config);
}
static unsigned token[2],finished[2],bad;
static bool online;
static unsigned sleeps[2];
extern "C" void hes_bulk_wait(unsigned fast){assert(fast<2);++sleeps[fast];}
extern "C" int hes_bulk_register(){return 1;}
extern "C" void hes_bulk_online(int on){online=on;}
extern "C" unsigned hes_bulk_claim(unsigned i,uint8_t *p){
    assert(online && i<2 && p);
    if(i)memset(p,0x23,HES_BULK_BLOCK);
    return token[i];
}
extern "C" int hes_bulk_current(unsigned i,unsigned t){return token[i]==t;}
extern "C" void hes_bulk_finish(unsigned i,unsigned t,const uint8_t *p,int ok){
    if(ok){assert(p && t==token[i]);++finished[i];}else ++bad;
    token[i]=0;
}
struct IO {
    struct Port {
        unsigned calls=0,events=0,failAt=0;
        unsigned pending(){return events;}
        bool waitUs(unsigned n){assert(n==1000);return ++calls!=failAt;}
    } port;
    uint32_t d[530]{};
    Trb162::Page transfer{};
    unsigned packet=0,issued=0,fail=0,cfg=0,alloc=0,init=0,clear[2]{};
    bool failStart=false;
    bool held=true;
    bool current(){return held;}
    void sync(){}
    bool command(unsigned ep,unsigned op,unsigned p0,unsigned p1){
        if(!ep){assert(op==0x20009 && !p0 && !p1 && d[456]==3);++cfg;return !failStart;}
        assert(ep==2 || ep==3);
        if(op==1)++init;
        if(op==2)++alloc;
        if(op==5 || op==0x805){++clear[ep-2];assert((op==0x805)==(ep==3 && packet==1024));}
        if(++issued==fail)return false;
        if(op==1)assert(p0==(4u|(packet<<3)|((ep&1)<<17)) && p1==((ep<<25)|0x100));
        else if(op==2)assert(p0==1 && !p1);
        else if(op==6){
            assert(!p0 && p1==Trb162::bus+576+64*(ep-2));
            auto &t=transfer.bulk[ep-2];
            assert(t.lo==BulkPages::bus+(ep-2)*HES_BULK_BLOCK && !t.hi && t.ctrl==0xc13 && t.size==32768);
        }else assert(op==4 || op==5 || op==0x805);
        d[515+ep*4]=op|(ep<<16);return true;
    }
    bool readCmd(unsigned ep,unsigned &c){c=d[515+ep*4];return held;}
    bool writeParam(unsigned ep,unsigned idx,unsigned v){assert(ep>=2 && idx<=2 && !v);return true;}
    bool writeCmd(unsigned ep,unsigned v){assert(v==(0xc08u|(ep<<16)));d[515+ep*4]=8;return true;}
};
static void use(unsigned s,unsigned fault){
    IO io;
    io.packet=BulkControl::packet(s);
    io.d[456]=3;io.d[83]=(16u<<12)|(8u<<18);
    token[0]=token[1]=0;finished[0]=finished[1]=bad=0;
    Control160 c;
    assert(c.negotiate(s));c.address=2;c.config=1;
    uint8_t data[HES_BULK_BLOCK*2]{};
    BulkEngine<IO> bulk(io,data);
    assert((c.bulk.offered=bulk.capable()));
    auto ctrl=[&](unsigned op,unsigned val,unsigned idx){
        assert(request(c,op,val,idx,0).action==Control160::status);
        assert(bulk.update(c));
        c.complete(true);
        return bulk.update(c);
    };
    io.fail=fault;io.failStart=fault==12;
    bool ok=ctrl(0x10b,1,0);
    if(fault==12 || (fault>=1 && fault<=4)){assert(!ok);return;}
    assert(ok && online && io.d[456]==15);
    sleeps[0]=sleeps[1]=0;
    bulk.pause();assert(sleeps[0]==1);
    auto complete=[&](unsigned i,unsigned left){
        auto &t=io.transfer.bulk[i];
        t.ctrl&=~1u;t.size=left;
        return bulk.event(0x44|(i<<1));
    };
    for(unsigned j=1;j<=20;j++){
        token[0]=17+j;token[1]=221+j;
        bool posted=bulk.poll();
        if(fault==5 || fault==6){assert(!posted);return;}
        assert(posted);
        if(fault==13){
            assert(bulk.shutdown() && !online && bad==2 && io.port.calls==2);
            assert(bulk.shutdown() && io.port.calls==2);
            return;
        }
        if(fault==14){
            token[0]=token[1]=0;
            assert(bulk.poll() && io.port.calls==2);
            io.port.events=8;
            assert(bulk.poll() && bulk.event(0x44) && bulk.event(0x46));
            io.port.events=0;
            assert(bulk.poll() && !bulk.event(0x44) && !bulk.event(0x46));
            return;
        }
        if(fault==15){
            io.port.failAt=1;
            assert(!bulk.shutdown() && !online && bad==1 && io.port.calls==2);
            assert(!bulk.shutdown() && io.port.calls==2);
            return;
        }
        if(j==1){
            for(unsigned i=0;i<13;i++)bulk.pause();
            assert(sleeps[0]==2 && sleeps[1]==12);
        }
        if(fault==7){assert(!bulk.event(0x44));return;}
        if(fault==8){io.transfer.bulk[0].lo^=4096;assert(!complete(0,0));return;}
        if(fault==9){assert(!complete(1,1));return;}
        if(fault==10){assert(!complete(0,32769));return;}
        if(fault==11){io.held=false;assert(!complete(0,0));return;}
        assert(complete(j&1,0) && complete(!(j&1),0));
    }
    assert(finished[0]==20 && finished[1]==20 && !bad);
    token[0]=1;assert(bulk.poll());assert(complete(0,1) && bad==1);
    token[0]=2;assert(bulk.poll());token[0]=0;
    assert(bulk.poll() && bulk.event(0x44) && io.port.calls==1);
    assert(bulk.poll() && !bulk.event(0x44));
    token[1]=3;assert(bulk.poll());
    assert(ctrl(0x203,0,0x81) && !online && io.port.calls==2);
    assert(ctrl(0x201,0,0x81) && online);
    assert(ctrl(0x201,0,1) && online);
    assert(io.clear[0]==1 && io.clear[1]==1 && io.cfg==1 && io.init==2);
    assert(ctrl(0x10b,0,0) && !online && io.d[456]==3);
    for(unsigned i=0;i<24;i++){
        assert(ctrl(0x10b,1,0) && online);
        assert(ctrl(0x10b,1,0) && online);
        assert(ctrl(0x10b,0,0) && !online && io.d[456]==3);
    }
    assert(io.cfg==1 && io.alloc==2 && io.init==98);
    assert(ctrl(9,1,0) && !online && io.cfg==1);
    assert(ctrl(0x10b,1,0) && io.cfg==2 && io.alloc==4 && io.init==100);
    assert(ctrl(0x203,0,1) && ctrl(0x203,0,0x81) && !online);
    assert(ctrl(0x201,0,1) && !online && io.clear[0]==2 && io.clear[1]==1);
    assert(ctrl(0x10b,1,0) && online && io.clear[1]==2 && io.cfg==2 && io.alloc==4);
    assert(ctrl(0x10b,0,0) && !online);
}
int main(){
    ConfigTime clock;
    assert(clock.elapsed(51,100)==51);
    for(unsigned i=0;i<12500;++i)assert(clock.elapsed(51+i,100+i/13)==51+i/13);
    assert(clock.elapsed(1,2400100)==2400051);
    assert(clock.elapsed(1,99)==~0u);
    pages();
    for(unsigned s:{0u,1u,4u,5u}){
        descriptors(s);
        for(unsigned f=0;f<=15;f++){use(s,f);assert(!online);}
    }
    puts("HES USB FS/HS/SS/SSP bulk, 16 mapped data pages, guards, 160 blocks, 192 interface reopens and cancellation OK");
}
