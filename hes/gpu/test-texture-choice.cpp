#include "HesTextureChoice.h"
#include <cassert>
#include <deque>
#include <vector>
#include <random>
struct Entry {
    uint64_t allocBytes;
    struct {void *cpu_ptr;uint64_t token_id,size_bytes;} res;
    uint64_t epoch=1;
    unsigned sampleCount=1;
    bool noCpuMap=true;
};
int main(){
    const uint64_t m=1u<<20;
    HesTextureChoice c(12*m);
    assert(!c.consider(12*m-1,true,true));
    assert(!c.consider(20*m+1,false,false));
    assert(c.consider(20*m,true,true) && c.exact && !c.optimal());
    assert(c.consider(16*m,false,false) && !c.exact);
    assert(c.consider(16*m,true,false) && !c.exact);
    assert(!c.consider(16*m,false,false));
    assert(c.consider(12*m,false,false) && !c.exact);
    assert(!c.consider(13*m,true,true));
    assert(c.consider(12*m,true,true) && c.optimal());
    assert(!c.consider(12*m,true,true));
    HesTextureChoice a(m);
    assert(!a.consider(2*m+1,false,false));
    assert(a.consider(2*m,false,false));
    HesTextureChoice b(UINT64_MAX-1);
    assert(b.consider(UINT64_MAX,true,false));
    HesTextureChoice empty(0);
    assert(!empty.consider(0,true,true));
    using Choice=HesTextureChoice;
    using Remaining=Choice::Remaining;
    std::deque<Entry> pool;
    std::vector<decltype(Entry::res)> retired;
    auto make=[&](uint64_t id,uint64_t n,bool view=false){
        Entry e{n,{view?&pool:nullptr,id,n}};
        e.noCpuMap=!view;
        return e;
    };
    uint64_t used=0;
    auto insert=[&](Entry e,size_t slots=Choice::entries,uint64_t cap=Choice::capacity){
        if(!Choice::makeRoom(pool,used,e,slots,cap,retired))return false;
        used+=e.allocBytes;
        pool.push_back(e);
        assert(used<=cap && pool.size()<=slots);
        return true;
    };
    auto reset=[&](uint64_t reserved=0){pool.clear(); retired.clear(); used=reserved;};
    // Only retired, unmapped storage may back an unmapped UBWC request.
    auto root=make(9,m);
    assert(Choice::unmapped(root));
    assert(!Choice::unmapped(make(10,m,true)));
    root.res.cpu_ptr=&root;
    assert(!Choice::unmapped(root));
    root.res.cpu_ptr=nullptr;
    root.res.size_bytes--;
    assert(!Choice::unmapped(root));
    root=make(11,m);
    root.epoch=0;
    assert(!Choice::unmapped(root));
    assert(!Choice::unmapped(make(14,4096,true)));
    assert(Choice::group(make(12,m/8,true))==Choice::TinyView);
    assert(Choice::group(make(13,m/8))==Choice::Short);
    for(unsigned i=0;i<Choice::tinySlots;++i)
        assert(insert(make(20+i,4096,true),Choice::tinySlots));
    assert(insert(make(90,4096,true),Choice::tinySlots));
    assert(retired.size()==1 && retired[0].token_id==20);
    assert(pool.size()==Choice::tinySlots && used==Choice::tinySlots*4096);
    reset();
    for(unsigned i=0;i<22;++i)assert(insert(make(20+i,192*1024,true)));
    Remaining smallViews(pool,true);
    assert(!smallViews.retain(pool[0]));
    for(size_t i=1;i<pool.size();++i)assert(smallViews.retain(pool[i]));
    assert(!smallViews.tiny && !smallViews.tinyCount);
    reset();
    for(unsigned i=0;i<6;++i)assert(insert(make(i+1,26*m)));
    for(unsigned i=0;i<4;++i)assert(insert(make(7+i,12*m,true)));
    for(unsigned i=0;i<16;++i)assert(insert(make(11+i,m,true)));
    for(unsigned i=0;i<4;++i)assert(insert(make(27+i,2*m)));
    assert(used==228*m && retired.empty());
    Remaining r(pool,true);
    assert(r.targets==156*m && r.views==48*m && r.small==8*m && r.smallViews==16*m);
    for(const auto &e:pool)assert(r.retain(e));
    assert(!r.targets && !r.views && !r.small && !r.smallViews);
    assert(!Remaining(pool,false).retain(pool[0]));
    assert(insert(make(31,26*m)));
    assert(insert(make(32,26*m)));
    assert(retired.size()==1 && retired[0].token_id==1);
    assert(used==254*m);
    assert(insert(make(33,3*m/2,true)));
    assert(insert(make(34,3*m/2,true)));
    assert(retired.size()==2 && retired[1].token_id==2);
    // A small view over quota takes priority over discarding a full target.
    reset();
    for(unsigned i=0;i<3;++i)assert(insert(make(40+i,26*m)));
    for(unsigned i=0;i<16;++i)assert(insert(make(43+i,m,true)));
    assert(insert(make(59,3*m,true),19,94*m));
    assert(retired.size()==3 && retired.front().token_id==43 && retired.back().token_id==45);
    assert(pool[2].res.token_id==42 && pool[3].res.token_id==46 && used==94*m);
    // A zero-fill reservation is never evicted. Failed admission is atomic.
    reset(12*m);
    assert(insert(make(60,8*m)));
    assert(insert(make(61,m/8)));
    assert(!insert(make(62,8*m),2,26*m));
    assert(used==20*m+m/8 && pool.size()==2 && retired.empty());
    assert(insert(make(63,m,true),2,21*m));
    assert(used==21*m && retired.size()==1 && retired[0].token_id==61);
    assert(!insert(make(64,0)));
    assert(!insert(make(65,UINT64_MAX)));
    assert(!insert(make(66,m),0));
    Entry invalid=make(67,m,true);
    invalid.res.size_bytes--;
    assert(Choice::group(invalid)==Choice::Short);
    invalid=make(68,m);
    invalid.sampleCount=2;
    assert(Choice::group(invalid)==Choice::Short);
    invalid=make(69,25*m,true);
    assert(Choice::group(invalid)==Choice::Short);
    invalid=make(70,m,true);
    invalid.noCpuMap=true;
    assert(Choice::group(invalid)==Choice::Short);
    // With 24 MiB detached, the mapped class only has 24 MiB left.
    reset(24*m);
    for(unsigned i=0;i<6;++i)assert(insert(make(201+i,26*m)));
    for(unsigned i=0;i<4;++i)assert(insert(make(211+i,12*m,true)));
    for(unsigned i=0;i<13;++i)assert(insert(make(221+i,m,true)));
    assert(used==241*m);
    assert(Choice::makeRoom(pool,used,make(250,20*m),159,Choice::capacity,retired,24*m));
    assert(used==229*m && retired.size()==1 && retired[0].token_id==211);
    assert(!Choice::makeRoom(pool,used,make(251,20*m),159,Choice::capacity,retired,240*m));
    // Mixed bursts, including packed entries, detached fills and evictions.
    reset(9*m);
    std::mt19937 random(8840);
    for(unsigned i=0;i<12000;++i){
        auto in=make(100+i,(1+(random()%256))*(m/8),random()&1);
        const auto old=pool;
        const auto before=used;
        retired.clear();
        const bool ok=insert(in,Choice::entries-1,Choice::capacity);
        if(!ok)assert(before==used && pool.size()==old.size() && retired.empty());
        size_t kept=0,gone=0;
        uint64_t total=9*m;
        for(const auto &e:old){
            if(gone<retired.size() && retired[gone].token_id==e.res.token_id)++gone;
            else{
                assert(kept<pool.size() && pool[kept++].res.token_id==e.res.token_id);
                total+=e.allocBytes;
            }
        }
        if(ok){total+=in.allocBytes; assert(pool[kept++].res.token_id==in.res.token_id);}
        assert(gone==retired.size() && kept==pool.size() && used==total);
    }
}
