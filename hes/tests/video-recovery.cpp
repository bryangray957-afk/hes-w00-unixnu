// SPDX-License-Identifier: GPL-2.0-only
#include "../video/HesIrisRecovery.h"
#include <cassert>
#include <cstdio>
#include <initializer_list>

static bool key(std::initializer_list<uint8_t> data){
    return HesIrisRecovery::av1Key(data.begin(),unsigned(data.size()));
}

int main(){
    HesIrisRecovery session{};
    for(unsigned n=0;n<9;++n){
        const uint64_t now=10000*(n+1);
        session.failed(now,125);
        assert(session.retiring && session.blocked(now+1000000,false));
        session.retiring=false;
        const unsigned delay=n==0?0:125u<<(n>4?3:n-1);
        assert(session.retryAt==now+delay && !session.blocked(now+delay,true));
        if(delay)assert(session.blocked(now+delay-1,true));
        assert(!session.blocked(now,false));
    }
    session={};
    assert(!session.retiring && !session.faults && !session.blocked(0,true));
    assert(!HesIrisRecovery::av1Key(nullptr,4));
    assert(!key({}) && !key({0x32}) && !key({0x32,0}) && !key({0x32,2,0}));
    assert(!key({0xb2,1,0}) && !key({0x33,1,0}));
    assert(!key({0x36}) && !key({0x36,1,1,0}));
    assert(key({0x36,0x08,1,0}) && key({0x32,0x81,0,0x10}));
    assert(key({0x12,0,0x0a,1,0,0x1a,1,0x10}));
    assert(key({0x12,0,0x30,0}) && !key({0x30,0x80}));
    assert(key({0x0a,1,0x18,0x32,1,0xe0}));
    assert(!key({0x0a,1,0x10,0x32,1,0xe0}));
    assert(!key({0x0a,0,0x32,1,0}));
    for(unsigned b=0;b<256;++b){
        const uint8_t frame[]={0x32,1,uint8_t(b)};
        assert(HesIrisRecovery::av1Key(frame,3)==(b<32));
    }
    uint8_t data[96]{};
    for(unsigned i=1;i<sizeof data;++i){
        data[0]=0x32;data[i]=0x80;
        assert(!HesIrisRecovery::av1Key(data,i+1));
    }
    for(unsigned i=0;i<33;++i){
        data[2*i]=0x12;data[2*i+1]=0;
    }
    data[64]=0x32;data[65]=1;data[66]=0;
    assert(!HesIrisRecovery::av1Key(data,67));
    assert(HesIrisRecovery::av1Key(data+2,65));
    // Exact-size allocations exercise the truncated OBU length and extension paths under ASan.
    uint32_t x=7;
    for(unsigned k=0;k<20000;++k){
        const unsigned size=1+(k%80);
        auto *buf=new uint8_t[size];
        for(unsigned i=0;i<size;++i){x=x*1664525u+1013904223u;buf[i]=uint8_t(x>>24);}
        volatile bool result=HesIrisRecovery::av1Key(buf,size);
        (void)result;
        delete[] buf;
    }
    puts("HES Iris AV1 bounded OBU parsing, 20000 truncated/random samples and 0/125/250/500/1000 ms retry OK");
}
