// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "HesOwnedWifiPool.h"
#include <cassert>
#include <cstdio>
#include <random>
#include <vector>
static void check(const heswifi::Pool &p){
    uint32_t offset=4096,used=4096;
    for(unsigned i=0;i<p.count;++i){
        const auto &b=p.blocks[i];
        assert(b.offset==offset && b.bytes && !(b.bytes&4095));
        assert(b.bytes<=p.bytes-offset);offset+=b.bytes;
        if(b.used)used+=b.bytes;
        if(i)assert(b.used || p.blocks[i-1].used);
    }
    assert(offset==p.bytes && used==p.used && p.used<=p.peak && p.peak<=p.bytes);
}
int main(){
    heswifi::Pool::Block blocks[1024]{};
    heswifi::Pool p;
    assert(!p.init(blocks,1024,8192,UINT64_C(0xfffff000)));
    assert(p.init(blocks,1024,128u<<20,UINT64_C(0x98001000)));
    assert(!p.allocate(0) && !p.allocate(SIZE_MAX));
    assert(!p.map(0,1) && !p.map(4096,SIZE_MAX));
    std::mt19937 random(341124);std::vector<uint32_t> live;
    for(unsigned i=0;i<100000;++i){
        if(!live.empty() && (random()%3)==0){
            const auto j=random()%live.size();
            const auto off=live[j];
            assert(p.release(off));assert(!p.release(off));
            assert(!p.map(off,1));live.erase(live.begin()+j);
        }else{
            const unsigned length=1+random()%(2u<<20);
            const uint32_t off=p.allocate(length);
            if(off){
                assert(p.map(off,length)==p.iova+off);
                unsigned align=4096;
                while(align<length && align<(16u<<20))align<<=1;
                assert(!((p.iova+off)&(align-1)));
                assert(!p.map(off,p.bytes));
                live.push_back(off);
            }
        }
        check(p);
    }
    for(auto off:live)assert(p.release(off));
    check(p);assert(p.used==4096 && p.count==1);
    heswifi::Pool limited;heswifi::Pool::Block one[1]{};
    assert(limited.init(one,1,8192,0x98001000));
    assert(limited.allocate(4096)==4096 && !limited.allocate(1));
    assert(limited.release(4096));check(limited);
    puts("Owned Wi-Fi pool: 100000 mixed operations, overflow, bounds, double-free and coalescing passed");
}
