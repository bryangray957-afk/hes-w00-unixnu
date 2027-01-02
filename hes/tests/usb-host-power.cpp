// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "HesHostPower.h"
#include <cassert>
#include <cstdio>
struct Service {
    unsigned long current=0;
    unsigned calls=0;
    int fault=0;
    unsigned long getPowerState() const {return current;}
    void makeUsable(){assert(calls++%3==0);}
    int changePowerStateTo(unsigned long n){assert(calls++%3==1 && n==3);return fault==1;}
    int changePowerStateToPriv(unsigned long n){assert(calls++%3==2 && n==3);return fault==2;}
};
int main(){
    using P=hesusb::RootPower;
    constexpr uint64_t base=0xa600000;
    for(unsigned off=0;off<0x8000;off+=4){
        assert(P::root(base,32,2,base+off)==(off==0x420 || off==0x430));
        assert(P::root(base,64,1,base+off)==(off==0x440));
    }
    assert(!P::root(base,0,2,base+0x400) && !P::root(base,32,3,base+0x420));
    const uint32_t keep=(1u<<16)|(3u<<5)|(1u<<9);
    for(unsigned i=0;i<0x40000;++i){
        assert(P::suspend(i)==((i&keep)==keep && !(i&(2u|16u|384u))));
        assert(!P::suspend(i|0x80000000u));
        assert(P::connected(i)==((i&0x213u)==0x203u && ((i>>5)&15)<3));
    }
    assert(!P::connected(~0u) && !P::connected(0x203u|(3u<<5)));
    Service s;
    assert(!P::request(s,0,true) && !P::request(s,~0ul,false) && !s.calls);
    assert(P::request(s,3,true)==1 && s.calls==3);
    s.current=3;
    for(s.fault=1;s.fault<=2;++s.fault)assert(P::request(s,3,true)==1);
    s.fault=0;
    assert(P::request(s,3,true)==2 && s.calls==12);
    assert(!P::request(s,3,false) && s.calls==12);
    s.current=1;
    assert(P::request(s,3,false)==1 && s.calls==15);
    puts("HES 26C5035r root port bounds, U3/reset/disable separation, IOPM retry and wake OK");
}
