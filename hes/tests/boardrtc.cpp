// SPDX-License-Identifier: BSD-2-Clause-Patent
// No physical mapping. Use the production SMEM reader and mock the EE0 observer.
#include "HesRtc.h"
#define HES_HONOR_QBG 1
#include "HesBattery.h"
#include <cassert>
#include <cstdlib>
#include <cstdio>
#include <cstring>
#include <initializer_list>
using namespace hes::rtc;
static constexpr unsigned p=0x1000,at=p+32,rec=at+16,toc=0x5000;
static uint32_t words[0x6000/4];
static const QcomSmem ram={reinterpret_cast<volatile uint8_t *>(words),sizeof words};
static uint32_t &cell(unsigned i){assert(!(i&3) && i<sizeof words);return words[i/4];}
static void seed(uint64_t adjust){
    memset(words,0,sizeof words);
    cell(toc)=0x434f5424;cell(toc+4)=1;cell(toc+8)=1;
    cell(toc+32)=p;cell(toc+36)=0x2000;cell(toc+44)=0xfffefffe;cell(toc+48)=32;
    cell(p)=0x54525024;cell(p+4)=0xfffefffe;cell(p+8)=cell(p+16)=0x2000;
    cell(p+12)=rec+bytes-p;
    cell(at)=0xa5a5|(item<<16);cell(at+4)=bytes;
    cell(rec+8)=1234;cell(rec+16)=uint32_t(adjust);cell(rec+20)=uint32_t(adjust>>32);
}
static uint64_t compute(uint64_t adjust,uint32_t raw){
    seed(adjust);
    unsigned position=0;
    assert(locate(ram,position)==Accepted && position==rec+16);
    uint32_t ticks=0;
    auto read=[&](unsigned reg,unsigned &v){
        if(reg==0x46){v=128;return true;}
        assert(reg>=0x48 && reg<=0x4b);
        v=(raw>>(8*(reg-0x48)))&255u;
        return true;
    };
    assert(sample(read,ticks) && ticks==raw);
    uint64_t seconds=0;
    assert(combine(offset(ram,position),offset(ram,position),ticks,1798449000,seconds)==Accepted);
    return seconds;
}
int main(int argc,char **argv){
    if(argc==3){
        const uint64_t a=strtoull(argv[1],nullptr,10);
        const unsigned ticks=unsigned(strtoul(argv[2],nullptr,10));
        const hes::battery::QbgUtc stamp(compute(a,ticks));
        return fwrite(&stamp,1,sizeof stamp,stdout)==sizeof stamp?0:1;
    }
    assert(compute(1800000000,155)==1800000155);
    unsigned pos=0;
    cell(at)=0xa5a5|(134<<16);assert(locate(ram,pos)==Missing);
    seed(1);cell(at+4)=487;assert(locate(ram,pos)==Malformed);
    seed(1);cell(at+8)=4u<<16;assert(locate(ram,pos)==Malformed);
    seed(1);cell(at+4)=0xfffffff8;assert(locate(ram,pos)==Malformed);
    seed(1);cell(p+12)=32;cell(p+16)=0x2000-32-bytes;
    const unsigned header=p+0x2000-32;
    cell(header)=0xa5a5|(item<<16);cell(header+4)=bytes;
    assert(locate(ram,pos)==Accepted && pos==header-bytes+16);
    cell(header+4)=bytes+8;assert(locate(ram,pos)==Malformed);
    seed(1);cell(at+4)=480;assert(locate(ram,pos)==Malformed);
    seed(1);cell(at+8)=1;assert(locate(ram,pos)==Malformed);
    seed(1);cell(at)=0;assert(locate(ram,pos)==Malformed);
    seed(1);cell(toc+48)=1;assert(locate(ram,pos)==Malformed);
    seed(1);cell(p+12)=~0u;assert(locate(ram,pos)==Global);
    seed(1);cell(toc+44)=0;assert(locate(ram,pos)==Global);
    uint32_t core[0x8000/4]={},owner[2048]={};
    core[0]=0x80000001;core[1]=2048;owner[apid]=4;core[0x3000/4+apid]=0x61;
    assert(identity(core,owner));
    for(unsigned k=0;k<8;k++){
        owner[apid]=k;assert(identity(core,owner)==(k==4));
    }
    owner[apid]=4;core[0x3000/4+apid]=0x71;assert(!identity(core,owner));
    uint64_t value=13;
    for(auto base:{0ull,1ull,~0ull,0x967a0580ull,1799999800ull,1831622401ull})
        assert(combine(base,base,100,1800000000,value)==Range && value==13);
    assert(combine(1800000000,1800000001,10,1800000000,value)==Changed && value==13);
    assert(combine(1799999900,1799999900,100,1800000000,value)==Accepted && value==1800000000);
    for(unsigned varying:{0xffu,0xffffu,0xffffffu})for(unsigned error=0;error<=13;error++){
        unsigned accesses=0,raw=varying;
        auto read=[&](unsigned reg,unsigned &v){
            if(++accesses==error)return false;
            if(reg==0x46){v=128;return true;}
            assert(reg>=0x48 && reg<=0x4b);
            v=(raw>>((reg-0x48)*8))&255;
            if(accesses==2)++raw;
            return true;
        };
        uint32_t ticks=0;
        bool ok=sample(read,ticks);
        assert(ok==(error==0 || error>12) && (ok?ticks==varying+1:!ticks));
    }
    uint32_t ticks=12345;
    assert(!sample([](unsigned,unsigned &v){v=0;return true;},ticks));
    assert(!sample([](unsigned,unsigned &v){v=255;return true;},ticks));
    unsigned changing=0;
    assert(!sample([&](unsigned reg,unsigned &v){v=reg==0x46?128:++changing;return true;},ticks));
    assert(ticks==12345);
    puts("HES PMK8850 read-only RTC, owner, SMEM, rollover, stale offset and dropped reads OK");
}
