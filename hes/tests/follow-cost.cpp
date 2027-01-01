// Host-only microbenchmark of the locked metadata comparison, excluding
// GPU execution, queue waiting and VM lookups. Never linked into a driver.
#include <algorithm>
#include <cassert>
#include <chrono>
#include <cstdio>
#include <cstdint>
#include "manifest.inc"
#include "HesPipelinePolicy.h"
struct Backing {
    bool imported()const{return true;}
    bool system()const{return false;}
    bool backed()const{return true;}
    bool quarantined()const{return false;}
    uint64_t bytes()const{return 4096ull*8192;}
};
struct Mapping {
    uint64_t handle=0;
    Backing *memory=nullptr;
    unsigned upper=0,spans=1,mapped_spans=1,maint_pins=0,alias_peers=0,alias_flags=0,work=0,gpu_write_jobs=0;
};
static Backing backing;
static Mapping table[512];
static NativeAdrenoSubmitManifest a{},b{};
__attribute__((noinline)) static bool run(){
    HesPipelinePolicy::Comparison test{};
    test.desktop=true;test.prior[0]=&a;
#ifndef HES_PREVIOUS_POLICY
    test.cachedMode[0]=0;test.observe(0);
#endif
    test.compare(b,[](uint64_t h){return &table[h];});
    return test.passed;
}
static void bench(const char *name,unsigned count,unsigned unique,unsigned shared,bool hole=false,bool clash=false){
    a.complete=b.complete=a.has_manifest=b.has_manifest=true;
    a.count=b.count=count;
    for(unsigned i=0;i<count;++i){
        unsigned h=1+i%unique,page=i/unique;
        a.entries[i]={h,page*(hole?4u:1u),1,2,0};
        b.entries[i]={h+(h<=shared?0:200),clash?0u:hole?4*page+1:1024+page,1,2,0};
    }
    const bool accepted=run();
    unsigned n=500000/(count+8);
    double ns[7];
    for(auto &t:ns){
        const auto start=std::chrono::steady_clock::now();
        for(unsigned i=0;i<n;++i){
            __asm__ volatile("" ::: "memory");
            assert(run()==accepted);
        }
        t=std::chrono::duration<double,std::nano>(std::chrono::steady_clock::now()-start).count()/n;
    }
    std::sort(ns,ns+7);
    std::printf("%-15s %s %7.1f ns/pair\n",name,accepted?"admit":"wait ",ns[3]);
}
int main(){
    for(unsigned i=0;i<512;++i)table[i]={i,&backing};
    bench("tiny",2,2,2);
    bench("no-common",160,160,0);
    bench("conflict",160,160,160,false,true);
    bench("shared-4",160,160,4);
    bench("shared-8",160,160,8);
    bench("repeat-8",160,8,8);
    bench("shared-160",160,160,160);
    bench("split-8",160,8,8,true);
    bench("split-1",160,1,1,true);
}
