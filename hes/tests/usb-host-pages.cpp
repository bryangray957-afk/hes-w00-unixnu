// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "../usb/HesHostPages.h"
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <initializer_list>
struct Memory {
    static inline uint8_t *blocks[4096]{};
    static inline unsigned n=0,stop=4096,cleaned=0;
    static inline bool duplicate=false;
    static constexpr uint64_t base=0x100000000ULL;
    static uint8_t *alloc(size_t bytes){
        assert(n<4096 && bytes==16384);
        if(n==stop)return nullptr;
        void *p=nullptr;
        assert(!posix_memalign(&p,16384,bytes));
        blocks[n++]=static_cast<uint8_t *>(p);
        return static_cast<uint8_t *>(p);
    }
    static uint64_t translate(uint8_t *p){
        for(unsigned i=0;i<n;i++){
            auto delta=uintptr_t(p)-uintptr_t(blocks[i]);
            if(delta<16384)return base+i*0x200000ULL+(duplicate?(delta&4095):delta);
        }
        assert(false);return 0;
    }
    static void clean(void *p,size_t size){assert(size && size<=4096 && !(uintptr_t(p)&63));++cleaned;}
    static void release(void *p,size_t size){
        assert(p && size==16384);
        for(unsigned i=0;i<n;i++)if(blocks[i]==p){blocks[i]=nullptr;free(p);return;}
        assert(false);
    }
    static void reset(){for(auto p:blocks)assert(!p);n=0;cleaned=0;duplicate=false;stop=4096;}
};
using T=hesusb::HostPages<Memory>;
#ifndef HES_USB_ROLE_FIXTURE
#include <algorithm>
#include <random>
#include <vector>
struct Source {
    uint64_t first=Memory::base+0x60000000,step=0x200000,run=4096,length=0;
    unsigned fail=0,calls=0;
    static bool segment(void *arg,uint64_t at,uint64_t &pa,uint64_t &n){
        auto &s=*static_cast<Source *>(arg);
        if(++s.calls==s.fail || at>=s.length || !s.run)return false;
        pa=s.first+s.step*(at/s.run)+(at%s.run);
        n=std::min(s.length-at,s.run-at%s.run);return true;
    }
    hesusb::HostRequest request(uint64_t n,uint64_t off=0){
        length=n+off;calls=0;
        return {1,2,off,n,1,32,3,this,segment};
    }
};
struct Sync {
    bool owned=true,acked=true;
    unsigned count=0;
    uint64_t last=0,span=0;
    bool valid(){return owned;}
    bool revoke(uint64_t bus,uint64_t bytes){
        assert(!((bus|bytes)&4095) && bytes && bus>=T::base && bus+bytes<=T::base+T::capacity);
        ++count;last=bus;span=bytes;
        return acked && owned;
    }
};
static bool managed(unsigned){return true;}
static void run(unsigned shift){
    const uint64_t low=Memory::base,high=low+(16ULL<<30);
    T t;Sync sync;Source s;
    assert(t.prepare(low,high,shift) && t.published && !t.mapped && t.used==515 && t.root()==low);
    assert(!t.prepare(low,high,shift) && Memory::cleaned==t.used);
    for(unsigned i=0;i<512;i++){
        assert(t.table(0)[i]==(i?0:t.frames[1].pa+3));
        assert(t.table(1)[i]==(i==1?t.frames[2].pa+3:0));
        assert(t.table(2)[i]==t.frames[i+3].pa+3);
        for(unsigned j=0;j<512;j++)assert(!t.table(i+3)[j]);
    }
    assert(!t.physical(low) && !t.physical(0x0a600000) && !t.physical(T::base+T::capacity));
    uint64_t a=1,len=1;
    auto reject=[&](const hesusb::HostRequest &r){
        assert(!t.map(r,a,len,managed,sync) && !a && !len && !t.nleases && !t.mapped && !t.failed);
    };
    for(unsigned i=0;i<14;i++){
        auto r=s.request(4096);
        switch(i){
        case 0:r.command=0;break;
        case 1:r.memory=0;break;
        case 2:r.alignment=3;break;
        case 3:r.bits=30;break;
        case 4:r.bits=65;break;
        case 5:r.access=0;break;
        case 6:r.access=4;break;
        case 7:r.segment=nullptr;break;
        case 8:r.length=0;break;
        case 9:r.length=T::capacity;break;
        case 10:r.offset=UINT64_MAX-2;break;
        case 11:r.alignment=T::capacity*2;break;
        case 12:r.offset=2;r.length-=2;r.alignment=4;break;
        case 13:sync.owned=false;break;
        }
        reject(r);sync.owned=true;
    }
    for(auto b:{uint64_t(0xa600000),low-4096,high,T::ceiling,UINT64_MAX-1}){
        s.first=b;reject(s.request(4096));
    }
    for(unsigned i=0;i<Memory::n;i++)for(unsigned j=0;j<4;j++){
        s.first=Memory::translate(Memory::blocks[i]+4096*j);
        reject(s.request(4096));  // all table, metadata and padding pages
    }
    s=Source{};
    for(unsigned j=1;j<=8;j++){
        s.fail=j;reject(s.request(4*4096));
        for(unsigned k=0;k<4;k++)assert(!t.physical(T::base+k*4096));
    }
    s.fail=0;
    s.step=1ULL<<21;
    auto r=s.request(16384);
    assert(!t.map(r,a,len,[&](unsigned p){return uint64_t(p)<<shift!=s.first+2*s.step;},sync));
    assert(!t.physical(T::base) && !t.mapped && !t.failed);
    r=s.request(1301*4096-7,3);
    r.access=1;
    assert(t.map(r,a,len,managed,sync) && len==r.length && a==T::base+3);
    assert(t.nleases==1 && t.mapped==1301 && !t.physical(T::base+1301*4096));
    for(unsigned i=0;i<1301;i++){
        assert(t.physical(a+i*4096)==s.first+i*s.step+3);
        assert(t.descriptor(a+i*4096)&0x80);
    }
    uint64_t b=0,m=0;
    auto second=s.request(4096);second.command=4;second.alignment=65536;
    assert(t.map(second,b,m,managed,sync) && b%65536==0 && !(t.descriptor(b)&0x80));
    assert(!t.unmap(1,4,a,len,sync) && !t.unmap(2,2,a,len,sync) && !t.unmap(1,2,a+1,len,sync));
    assert(!t.unmap(1,2,a,len+1,sync) && t.nleases==2);
    assert(t.unmap(1,2,a,len,sync) && sync.span==1301*4096 && !t.physical(a));
    assert(!t.unmap(1,2,a,len,sync) && t.physical(b)==s.first && t.mapped==1);
    assert(t.unmap(1,4,b,m,sync) && !t.mapped && !t.nleases);
    s.run=1500;s.first+=37;
    r=s.request(4500);
    assert(t.map(r,a,len,managed,sync) && len==3*4096 && a==T::base+37);
    for(unsigned i=0;i<3;i++)assert(t.physical(a+i*4096)==s.first+s.step*i);
    assert(t.unmap(1,2,a,len,sync));
    // Fill every receipt, retire alternate requests in random order, then
    // refill. No allocation or release of table storage during transfers.
    s=Source{};
    struct Receipt{uintptr_t md,cmd;uint64_t addr,bytes;};
    const auto before=Memory::n;
    std::vector<Receipt> live;
    std::mt19937 gen(0x243u);
    for(unsigned pass=0;pass<4;pass++){
        while(live.size()<T::per*T::slabs-1){
            auto q=s.request((gen()%17+1)*4096);
            q.memory=gen()+1ull;q.command=gen()+1ull;
            assert(t.map(q,a,len,managed,sync));
            live.push_back({q.memory,q.command,a,len});
        }
        assert(!t.map(s.request(4096),a,len,managed,sync));
        std::shuffle(live.begin(),live.end(),gen);
        while(live.size()>(pass==3?0:1900)){
            const auto x=live.back();live.pop_back();
            assert(t.physical(x.addr)==s.first && t.unmap(x.md,x.cmd,x.addr,x.bytes,sync));
        }
    }
    assert(!t.mapped && !t.nleases && !t.head && !t.tail && before==Memory::n);
    assert(t.map(s.request(8192),a,len,managed,sync));sync.acked=false;
    assert(!t.unmap(1,2,a,len,sync) && t.failed && t.nleases==1);
    assert(!t.pte(a) && !t.pte(a+4096) && !t.map(s.request(4096),b,m,managed,sync));
    t.release();Memory::reset();
}
int main(){
    for(unsigned shift:{12u,14u})run(shift);
    for(unsigned n=0;n<T::groups+T::slabs;n++){
        T t;Memory::stop=n;
        assert(!t.prepare(Memory::base,Memory::base+(16ULL<<30),14) && !t.published);
        t.release();Memory::reset();
    }
    T t;Memory::duplicate=true;
    assert(!t.prepare(Memory::base,Memory::base+(16ULL<<30),14));
    t.release();Memory::reset();
    puts("HES xHCI IOMapper: zero default, 4/16K VM, 1301 DMA fragments, 4095 live leases, read-only, all OOM/rollback/timeout OK");
}
#endif
