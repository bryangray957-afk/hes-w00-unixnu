// Replay the THESCI1500 transactions observed by goodix_stock.py.
// The real transport, identification, descriptor parser and ACK loop run.
#include "../package/HesGoodix.h"
#include <cassert>
#include <cstdio>
#include <cstring>
#include <vector>
extern "C" {
#include "GeniSpi.h"
}
using G=hes::Goodix;
using Start=G::Start;
static G panel;
static geni_spi spi;
static Start reply;
static unsigned frame,cmd,variant,failAt,step,shortReads,bodyReads,stale,ackAt;
static std::vector<uint8_t> info;
static std::vector<unsigned> writes,waits,answers;
extern "C" void hes_goodix_sleep(unsigned n){waits.push_back(n);}
extern "C" void hes_touch_cancel(){assert(false);}
extern "C" bool hes_touch_frame(const HesFinger *,unsigned){assert(false);return false;}
static void put(unsigned off,unsigned value,unsigned bytes=2){
    assert(off+bytes<=info.size());
    for(unsigned i=0;i<bytes;++i)info[off+i]=value>>(8*i);
}
static void seal(){
    put(0,info.size());
    unsigned sum=0;
    for(unsigned i=0;i<info.size()-2;++i)sum+=info[i];
    put(info.size()-2,sum);
}
static void descriptor(bool v2){
    info.assign(v2?82:169,0);
    info[3]=v2?2:1;
    if(v2){
        put(12,(0x14u<<20)|8,4);
        info[16]=28;info[17]=44;
        put(20,(0x78u<<20)|32,4);
        put(24,cmd,4);put(28,16);
        put(52,(0xa0u<<20)|28,4);put(56,frame,4);
    }else{
        info[28]=28;info[29]=44;
        const uint8_t fields[]={2,1,0,2,0,1,3,0,0,0,1,4,0};
        memcpy(info.data()+32,fields,sizeof(fields));
        put(45,cmd,4);put(49,16);put(69,frame,4);
    }
    seal();
}
static int exchange(const uint8_t *tx,uint8_t *rx,unsigned n){
    assert(tx && rx && n>8 && n<=1032);
    if(++step==failAt)return -7;
    unsigned address=0;
    for(unsigned i=1;i<=4;++i)address=(address<<8)|tx[i];
    memset(rx,0xcc,n);
    if(tx[0]==0xf0){
        assert(address==cmd && n==21);
        unsigned op=tx[8];
        assert(op==0xb5 || op==0xa5 || op==0x90);
        uint8_t packet[16]={0,0,8,uint8_t(op),uint8_t(op!=0xa5)};
        packet[8]=8+packet[3]+packet[4];
        assert(!memcmp(tx+5,packet,16));
        writes.push_back(op);
        return 0;
    }
    assert(tx[0]==0xf1);
    for(unsigned i=5;i<n;i++)assert(tx[i]==255);
    auto *p=rx+8;
    if(address==0x10014){
        assert(n==36);
        memset(p,0,28);p[0]=7;p[6]=variant;p[26]=7+variant;
    }else if(address==0x10070){
        assert(n==10 || n==info.size()+8);
        memcpy(p,info.data(),n-8);
        if(n==10)++shortReads;
        else if(++bodyReads<=stale)p[n-9]^=1;
    }else{
        assert(address==cmd && n==24 && !writes.empty());
        unsigned a=ackAt<answers.size()?answers[ackAt]:0x80;
        ++ackAt;p[1]=uint8_t(a);p[3]=writes.back();p[4]=p[3]!=0xa5;
        if(a&256)p[3]^=1;
        if(a&512)p[4]^=1;
    }
    return 0;
}
extern "C" int geni_spi_transfer(geni_spi *dev,const uint8_t *tx,uint8_t *rx,size_t n,int keep){
    assert(dev==&spi && !keep);
    return exchange(tx,rx,unsigned(n));
}
static void reset(){
    failAt=step=shortReads=bodyReads=stale=ackAt=0;
    waits.clear();writes.clear();answers.clear();
}
static bool start(){
    unsigned before=panel.bus.frameAddress,bytes=panel.bus.frameBytes;
    bool ok=hes_goodix_start_frames(&panel,&reply);
    assert(panel.bus.frameAddress==before && panel.bus.frameBytes==bytes);
    assert(ok==(reply.status==Start::Reporting || reply.status==Start::ReportingNoTune));
    return ok;
}
int main(){
    spi.cur_speed_hz=9600000;
    assert(!hes_goodix_start_frames(nullptr,&reply) && !hes_goodix_start_frames(&panel,nullptr));
    for(auto id:{0u,2u}){
        variant=id;cmd=id?0x10274:0x10174;frame=id?0x10474:0x1058c;
        assert(panel.configure(&spi));
        panel.bus.exchange=id?exchange:nullptr;
        reset();assert(!start() && !step);
        assert(panel.identify()==(id?G::Alternate:G::Standard));
        assert(panel.bus.frameAddress==frame);
        panel.bus.frameAddress=id?0x1058c:0x10474;
        reset();assert(!start() && !step);panel.bus.frameAddress=frame;
        for(bool v2:{false,true}){
            descriptor(v2);reset();
            assert(start() && reply.status==Start::Reporting && reply.opcode==0x90 &&
                reply.ack==0x80 && reply.layout==(v2?2u:1u));
            assert(writes==std::vector<unsigned>({0xb5,0xa5,0x90}) && step==8 && ackAt==3);
            assert(waits==std::vector<unsigned>({1,200,1,1,10}));
            reset();stale=2;assert(start() && bodyReads==3 && waits[0]==20 && waits[1]==20);
            reset();failAt=2;assert(start() && waits[0]==5 && shortReads==2);
            reset();stale=3;assert(!start() && reply.status==Start::InfoChecksum && writes.empty());
            for(unsigned off:{v2?24u:45u,v2?56u:69u,v2?28u:49u}){
                descriptor(v2);reset();put(off,0);seal();
                assert(!start() && reply.status==Start::Mismatch && writes.empty());
            }
            descriptor(v2);reset();
            put(v2?20:32,v2?0:9,1);seal();
            assert(!start() && reply.status==Start::InfoLayout && writes.empty());
            descriptor(v2);reset();
            if(v2)put(12,(0xa0u<<20)|8,4);
            else put(40,1,1);
            seal();assert(!start() && reply.status==Start::InfoLayout && writes.empty());
            descriptor(v2);
            for(unsigned size:{0u,1u,13u,1025u,65535u}){
                put(0,size);reset();assert(!start() && !bodyReads && !writes.size() && shortReads==3);
            }
            // Boundaries inside every field. No parsing outside the declared length.
            for(unsigned len=14;len<(v2?82u:75u);++len){
                descriptor(v2);info.resize(len);seal();reset();assert(!start() && writes.empty());
            }
        }
        descriptor(true);
        for(unsigned code:{0u,2u,3u,1u,0x180u,0x280u}){
            reset();answers={0x80,0x80,code};
            assert(start() && ackAt==4 && writes.size()==(code==0 || code==2?3u:4u));
            assert(waits[3]==(code==0?2u:code==2 || code==3?10u:1u));
        }
        reset();answers.assign(25,0);
        assert(start() && reply.status==Start::ReportingNoTune && writes.size()==7 && ackAt==27);
        reset();answers.assign(26,0);answers[0]=0x80;
        assert(!start() && reply.status==Start::CommandAck && writes.size()==6 && reply.opcode==0xa5 && ackAt==26);
        reset();answers.assign(7,0x180);answers[0]=answers[1]=0x80;
        assert(!start() && reply.status==Start::CommandAck && writes.size()==7 && reply.opcode==0x90);
        for(unsigned failure=3;failure<=8;++failure){
            reset();failAt=failure;assert(!start() && step==failure && reply.status==Start::CommandIO);
        }
        reset();spi.cur_speed_hz=10000001;
        assert(!start() && !step);spi.cur_speed_hz=9600000;
        reset();failAt=1;assert(panel.identify()==G::NoTransfer && !start() && step==1);
    }
    puts("Goodix AFE: 4 valid layouts, invalid lengths, register pairs, every partial field, ACK and I/O failures passed");
}
