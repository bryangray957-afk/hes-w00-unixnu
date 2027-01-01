// Host model for the generated daily fence probe, interrupt and worker.
#include <cassert>
#include <cstdio>
#include <cstdint>
#include <initializer_list>
#include <thread>
#include "../display/HesValidated.h"
#include "manifest.inc"
#include "HesManifestIndex.h"
#include "HesAsyncClient.h"
#include "HesPipelinePolicy.h"
#include "scanout-audit.inc"
#include "HesImportScope.h"
#include "HesWindowSubmit.h"

static void checkPrivateGrowth(){
    struct Memory {
        bool owned=true,external=false,live=true,failed=false;
        bool system()const{return owned;}
        bool imported()const{return external;}
        bool backed()const{return live;}
        bool quarantined()const{return failed;}
    } mem;
    struct Entry {
        uint64_t handle=0;
        Memory *memory=nullptr;
        unsigned upper=0,spans=1,mapped_spans=1,alias_flags=0,alias_peers=0,maint_pins=0,jobs=0,gpu_write_jobs=0,work=0;
    } a[32];
    for(unsigned i=0;i<32;i++)a[i]={101+i,&mem};
    unsigned visits=0;
    auto lookup=[&](uint64_t h){
        assert(h>=101 && h<133);
        ++visits;
        return &a[h-101];
    };
    using HesPipelinePolicy::privateGrowth;
    assert(!privateGrowth(0,0,lookup) && !privateGrowth(110,109,lookup));
    assert(privateGrowth(101,101,lookup) && !privateGrowth(101,134,lookup) && !visits);
    assert(privateGrowth(101,133,lookup) && visits==32);
    assert(!privateGrowth(101,133,[&](uint64_t h){return h==129?nullptr:lookup(h);}));
    auto hole=[&](uint64_t h){return h>=133 || h==129?nullptr:lookup(h);};
    assert(privateGrowth(101,133,hole,true));
    assert(privateGrowth(101,229,hole,true) && !privateGrowth(101,230,hole,true));
    for(auto flag:{&a[4].upper,&a[4].alias_flags,&a[4].alias_peers,&a[4].maint_pins,
                   &a[4].jobs,&a[4].gpu_write_jobs,&a[4].work}){
        *flag=1;assert(!privateGrowth(101,133,lookup) && !privateGrowth(101,133,hole,true));*flag=0;
    }
    for(auto flag:{&mem.owned,&mem.external,&mem.live,&mem.failed}){
        *flag=!*flag;assert(!privateGrowth(101,133,lookup));*flag=!*flag;
    }
    a[4].mapped_spans=0;assert(!privateGrowth(101,133,lookup));
    a[4].mapped_spans=1;a[4].handle=104;assert(!privateGrowth(101,133,lookup));
}

static void checkPages(){
    struct Memory {
        size_t size=64*4096;
        bool external=true,live=true,failed=false,owned=false;
        bool system()const{return owned;}
        bool imported()const{return external;}
        bool backed()const{return live;}
        bool quarantined()const{return failed;}
        size_t bytes()const{return size;}
    } mem;
    struct Mapping {
        uint64_t handle=1;
        Memory *memory=nullptr;
        unsigned upper=0,spans=1,mapped_spans=1,maint_pins=0,alias_peers=0,alias_flags=0,work=0,gpu_write_jobs=0;
    } map{1,&mem};
    static NativeAdrenoSubmitManifest a{},b{},c{};
    a.has_manifest=a.complete=true;a.count=1;
    a.entries[0]={1,0,2,2,0};
    b=c=a;b.entries[0].offset_pages=2;c.entries[0].offset_pages=3;
    HesPipelinePolicy::Comparison test{};
    auto run=[&](bool pass,bool ranged){
        test.compare(b,[&](uint64_t h){return h==1?&map:nullptr;});
        assert(test.passed==pass && test.ranged==ranged);
    };
    run(false,false);
    test.prior[0]=&a;run(false,false);
    test.desktop=true;run(true,true);
    test.prior[1]=&c;run(false,false);
    c.entries[0].offset_pages=4;run(true,true);
    c.complete=false;run(false,false);
    test.prior[1]=nullptr;
    for(auto flag:{&map.upper,&map.maint_pins,&map.alias_flags,&map.alias_peers}){
        *flag=1;run(false,false);*flag=0;
    }
    for(auto flag:{&mem.external,&mem.live,&mem.failed}){
        *flag=!*flag;run(false,false);*flag=!*flag;
    }
    map.mapped_spans=0;run(false,false);map.mapped_spans=1;
    mem.size=4*4096-1;run(false,false);mem.size=4*4096;run(true,true);
    mem.size=64*4096;
    b.entries[0].offset_pages=UINT32_MAX;run(false,false);
    b.entries[0].offset_pages=2;
    // A read beyond a write still extends the maintained range.
    a.entries[1]={1,5,1,1,0};a.count=2;run(false,false);
    a.entries[1].offset_pages=0;run(true,true);
    b.entries[1]={1,1,1,1,0};b.count=2;run(false,false);
    a.entries[0].access=b.entries[0].access=1;run(true,false);
    // Exercise both index paths and a repeated handle in the last slot.
    for(unsigned count:{1u,2u,4u,16u,HesManifestIndex::Capacity}){
        a.count=b.count=count;
        for(unsigned i=0;i<count;++i){
            a.entries[i]={1,0,2,1,0};
            b.entries[i]={1,2,2,1,0};
        }
        b.entries[count-1].access=2;run(true,true);
        a.entries[count-1].page_count=3;run(false,false);
    }
    // A live imported/owned BO with no CPU maintenance may use the
    // actual segments. A change in cache mode or imports closes this path.
    using namespace HesPipelinePolicy;
    ImportWindow window{};
    const auto invalid=UnknownMode;
    window.record(17,0x10000,3,1,0);
    assert(window.modeAt(17,0x10000,3,1)==0);
    for(unsigned q:{0u,13u,16u,21u})assert(window.modeAt(q,0x10000,3,1)==invalid);
    assert(window.modeAt(17,0x20000,3,1)==invalid);
    assert(window.modeAt(17,0x10000,4,1)==invalid);
    assert(window.modeAt(17,0x10000,3,2)==invalid);
    window.record(21,0x10000,3,1,0);
    assert(window.modeAt(17,0x10000,3,1)==invalid);
    window.clear();assert(window.modeAt(21,0x10000,3,1)==invalid);
    a.count=2;b.count=1;
    a.entries[0]={1,0,2,2,0};a.entries[1]={1,6,1,1,0};
    b.entries[0]={1,2,4,2,0};
    test.cachedMode[0]=0;test.observe(1);run(false,false);
    test.observe(0);run(true,true);
    for(unsigned work:{1u,2u,4u,7u}){map.work=work;run(false,false);}
    map.work=8;run(true,true);
    map.gpu_write_jobs=1;run(false,false);map.gpu_write_jobs=0;
    map.alias_peers=1;run(false,false);map.alias_peers=0;
    b.entries[0].page_count=5;run(false,false); // write intersects read
    b.entries[0].access=1;run(true,true); // only read/read overlaps
    mem.external=false;run(false,false);mem.owned=true;run(true,true);
    map.work=2;run(false,false);map.work=0;
    b.entries[0].offset_pages=1;run(false,false);
    b.entries[0].offset_pages=2;
    c=a;test.prior[1]=&c;test.observe(0);run(false,false);
    test.cachedMode[1]=0;test.observe(0);run(true,true);
    test.prior[1]=nullptr;
    // Distinct handles including bucket collisions. The last one must
    // be checked even after the old eight-handle threshold.
    Mapping maps[HesManifestIndex::Capacity];
    a.count=b.count=HesManifestIndex::Capacity;
    for(unsigned i=0;i<a.count;++i){
        maps[i]=map;maps[i].handle=i+1;
        a.entries[i]={i+1,0,1,2,0};b.entries[i]={i+1,1,1,2,0};
    }
    unsigned visits=0;
    auto lookup=[&](uint64_t h){++visits;assert(h && h<=a.count);return &maps[h-1];};
    test.compare(b,lookup);assert(test.passed && test.ranged && visits==a.count);
    b.entries[b.count-1].offset_pages=0;test.compare(b,lookup);assert(!test.passed);
    // Compare against a direct pairwise page oracle, with duplicate
    // handles, arbitrary ordering, collisions and either queue depth.
    uint32_t rand=371;
    auto random=[&](){rand=rand*1664525u+1013904223u;return rand>>8;};
    for(unsigned pass=0;pass<12000;++pass){
        for(auto *list:{&a,&b,&c}){
            list->count=1+random()%24;
            for(unsigned i=0;i<list->count;++i){
                auto &e=list->entries[i];
                e.vm_handle=1+random()%32;e.access=1+random()%3;
                e.offset_pages=random()%56;e.page_count=1+random()%8;
            }
        }
        bool valid=true;
        test.prior[1]=(pass&1)?&c:nullptr;
        test.observe(0);
        for(auto *prev:test.prior)if(prev){
            for(unsigned i=0;i<prev->count;++i)for(unsigned j=0;j<b.count;++j){
                const auto &x=prev->entries[i],&y=b.entries[j];
                if(x.vm_handle==y.vm_handle && ((x.access|y.access)&2u) &&
                   x.offset_pages<y.offset_pages+y.page_count &&
                   y.offset_pages<x.offset_pages+x.page_count)valid=false;
            }
        }
        test.compare(b,[&](uint64_t h){return &maps[h-1];});
        assert(test.passed==valid);
    }
    puts("Follow admission: import generations, private holes, 160 handles, maintenance and 12000 range oracles OK");

}

static void checkWindowSubmit(){
    HesWindowSubmit update{};
    assert(!update.inside(100));
    update.begin(100,true);
    assert(!update.inside(99) && update.inside(100) && update.inside(150000099));
    assert(!update.inside(150000100));
    update.begin(101,true);
    assert(!update.inside(102));update.close();
    assert(!update.inside(103));update.close();
    update.begin(200,false);assert(!update.inside(201));update.close();
    update.begin(300,true);assert(update.inside(301));update.close();
    assert(!update.inside(302));
    for(unsigned i=0;i<256;++i)
        assert(HesWindowSubmit::candidate(i&1,i&2,i&4,i&8,i&16,i&32,i&64,i&128)==!i);
}

static void checkImportScope(){
    static HesScanoutAudit audit{};
    static NativeAdrenoSubmitManifest list{};
    NativeAdrenoGlobalImportIndex index{};
    NativeAdrenoMemory a{{0x400000,4096*8}},b{{0x500000,4096*8}},
        remote{{0x600000,4096*8}},sub{{0x602000,4096}},overlap{{0x503000,4096}};
    auto lookup=[&](uint64_t h){return h==1?&a:h==2?&b:nullptr;};
    auto inspect=[&](bool noImports=false){
        HesImportScope probe{&index,false,false};
        probe.inspect(list,noImports,audit,lookup);
        return probe;
    };
    list.has_manifest=list.complete=true;
    assert(inspect(true).privateOnly && !inspect().privateOnly);
    index.trackMap(&a);index.trackMap(&b);index.trackMap(&remote);index.trackMap(&sub);
    assert(index.hasPartialAlias() && !index.degraded());
    static HesImportProofs proofs{};
    auto cached=[&]{
        HesImportScope probe{&index,false,false};
        probe.inspect(list,false,audit,lookup,&proofs);
        return probe.clear;
    };
    list.count=2;
    list.entries[0]={1,0,2,1,0};
    list.entries[1]={2,0,1,2,0};
    assert(inspect().clear && !inspect(true).clear);
    list.count=3;
    list.entries[2]={1,3,2,2,0};
    assert(cached() && proofs.walks==2 && !proofs.hits);
    assert(cached() && proofs.hits==2 && proofs.saved==16);
    list.entries[2].offset_pages=7;
    assert(!cached()); // the third range must be checked even on a hit
    list.count=2;
    unsigned pages=7;
    assert(!proofs.check(a,index,pages,audit) && pages==7);
    list.entries[1].offset_pages=8;assert(!inspect().clear);
    list.entries[1].offset_pages=0;list.entries[1].vm_handle=3;assert(!inspect().clear);
    list.entries[1].vm_handle=2;
    list.reasons=1;assert(!inspect().clear);list.reasons=0;
    list.complete=false;assert(!inspect().clear);list.complete=true;
    // The overlap is outside the declared range of the second entry.
    proofs.invalidate();index.trackMap(&overlap);
    assert(!cached() && !inspect().clear);
    proofs.invalidate();index.trackUnmap(&overlap);
    assert(!cached() && !inspect().clear);
    list.entries[1].vm_handle=1;assert(inspect().clear);
    unsigned remaining=7;
    assert(!audit.unmixed(a,index,remaining) && remaining==7);
    remaining=8;
    assert(audit.unmixed(a,index,remaining) && !remaining);
    NativeAdrenoMemory wide{{1ull<<36,4096}},bad{{0x1000,1}};
    remaining=100;assert(!audit.unmixed(wide,index,remaining));
    index.trackMap(&bad);assert(!inspect().clear);
    list.count=0;assert(!inspect(true).privateOnly);
    assert(!cached());

    // Equal first, middle and last pages cannot hide a changed interior.
    struct SpanList {
        NativeAdrenoPhysicalSpan spans_[4]={{0x400000,4096},{0x401000,4096},
                                           {0x402000,4096},{0x403000,4096}};
        auto spans()const{return spans_;}
        unsigned spanCount()const{return 4;}
        unsigned bytes()const{return 16384;}
        bool imported()const{return true;}
    } ranges;
    NativeAdrenoGlobalImportIndex other{};
    NativeAdrenoMemory first{{0x400000,16384}};
    other.trackMap(&remote);other.trackMap(&sub);other.trackMap(&first);
    proofs.invalidate();
    pages=12;
    assert(proofs.check(ranges,other,pages,audit));
    assert(proofs.check(ranges,other,pages,audit) && pages==4);
    ranges.spans_[1].physical=0x602000;
    assert(!proofs.check(ranges,other,pages,audit));
    // The locked VM path can remember large immutable scatter lists.
    // Same handle from a different process, same table with a new handle
    // and a remap in the same process must all revalidate.
    constexpr uint64_t table=(9ull<<48)|0x809000;
    static struct Scatter {
        NativeAdrenoPhysicalSpan spans_[96];
        auto spans()const{return spans_;}
        unsigned spanCount()const{return 96;}
        unsigned bytes()const{return 96*4096;}
        bool imported()const{return true;}
    } scatter{};
    NativeAdrenoMemory large{{0x800000,96*4096}},inner{{0x831000,4096}};
    proofs.invalidate();other.trackMap(&large);
    for(unsigned i=0;i<96;++i)scatter.spans_[i]={0x800000+4096ull*i,4096};
    auto fast=[&](uint64_t root,uint64_t handle){
        unsigned left=99;
        const bool yes=proofs.check(scatter,other,left,audit,root,handle);
        if(yes)assert(left==3);
        return yes;
    };
    const auto before=proofs.walks;
    assert(fast(table,7) && proofs.walks==before+1);
    assert(fast(table,7) && proofs.identityHits==1 && proofs.walks==before+1);
    pages=95;assert(!proofs.check(scatter,other,pages,audit,table,7) && pages==95);
    assert(fast(table+(1ull<<48),7) && fast(table+4096,7) && fast(table,8));
    assert(fast(0,7) && fast(0,7) && fast(table,0) && fast(table|1,7));
    assert(proofs.identityHits==1 && proofs.walks==before+8);
    proofs.invalidate();other.trackMap(&inner);
    assert(!fast(table,7));
    proofs.invalidate();other.trackUnmap(&inner);
    assert(!fast(table,7));
    proofs.invalidate();other.trackUnmap(&large);other.trackMap(&large);
    assert(fast(table,7) && fast(table,7) && proofs.identityHits==2);
    proofs.epoch=UINT64_MAX;proofs.invalidate();
    for(const auto &p:proofs.live)assert(!p.epoch);
    for(const auto &p:proofs.proofs)assert(!p.epoch);

    struct Mapping {uint64_t handle;} x{5},y{37};
    HesAuditMappings<Mapping> cache{};
    unsigned calls=0;
    auto find=[&](uint64_t h){++calls;return h==5?&x:h==37?&y:nullptr;};
    assert(cache.get(5,find)==&x && cache.get(5,find)==&x && calls==1);
    assert(cache.get(37,find)==&y && cache.get(5,find)==&x && calls==3);
    assert(!cache.get(69,find) && !cache.get(69,find) && calls==5);
}

static void checkClient(){
    checkWindowSubmit();
    checkImportScope();
    static NativeAdrenoSubmitManifest input{},resolved{};
    for(unsigned i=0;i<4096;++i){
        input.has_manifest=i&1;input.complete=i&2;input.reasons=i&4;input.count=!!(i&8);
        resolved.has_manifest=i&16;resolved.complete=i&32;resolved.reasons=i&64;resolved.count=!!(i&128);
        const bool owned=i&256,scoped=i&512,partial=i&1024,present=i&2048;
        const bool offer=HesAsyncClient::eligible(owned?97:0,scoped,partial,present?&input:nullptr,resolved);
        assert(offer==(i==0x9bb));
        const bool verified=HesAsyncClient::eligible(owned?97:0,scoped,partial,present?&input:nullptr,resolved,true);
        assert(verified==(i==0x9bb || i==0x933));
    }
    input.reasons=resolved.reasons=0;
    for(int pid:{-1,0,1})assert(!HesAsyncClient::eligible(pid,false,false,&input,resolved));
    assert(HesAsyncClient::eligible(2,false,false,&input,resolved));
    input.count=resolved.count=5;
    for(unsigned i=0;i<5;++i){
        input.entries[i]={10+i,i,1,1,0};
        resolved.entries[i]={10+i,i+10,1,1,0};
    }
    assert(HesPipelinePolicy::independent(input,resolved));
    input.entries[3].access=2;
    assert(!HesPipelinePolicy::independent(input,resolved));
    resolved.entries[3].vm_handle=90;
    assert(HesPipelinePolicy::independent(input,resolved));
    resolved.entries[4].access=2;
    assert(!HesPipelinePolicy::independent(input,resolved));
    resolved.entries[4].vm_handle=91;
    resolved.reasons=1;
    assert(!HesPipelinePolicy::independent(input,resolved));
}

static void checkValidated(){
    HesValidated<unsigned> q{};
    unsigned keys[65]{};
    for(unsigned i=0;i<64;++i)assert(q.add(keys+i,100+i));
    const auto first=q.find(keys);
    assert(first.id && !q.add(keys+64,888) && q.count()==64);
    assert(q.add(keys,999) && q.find(keys).id==first.id && q.find(keys).at==100);
    q.remove(keys);
    assert(!q.find(keys).id && q.add(keys,1234));
    q.withdraw(0,first.id);
    assert(q.find(keys).id!=first.id && q.find(keys).at==1234);
    q.reset();assert(!q.count() && !q.find(keys+63).id);
    auto submit=[&](unsigned k){
        uint64_t last=0;
        for(unsigned i=1;i<=512;++i){
            assert(q.add(keys+k,i));
            const auto item=q.find(keys+k);
            assert(item.id>last && item.at==i);
            last=item.id;
            q.remove(keys+k);
        }
    };
    std::thread a(submit,1),b(submit,2),c(submit,3);
    submit(0);
    a.join();b.join();c.join();
    assert(!q.count());
}

static void checkIndex(){
    NativeAdrenoSubmitManifest m{};
    for(unsigned n=0;n<=NativeAdrenoAbiMaxManifestFlexAccesses;n++){
        m.count=n;
        for(unsigned i=0;i<n;i++)m.entries[i].vm_handle=(uint64_t(i%11)<<40)|(i%13);
        for(unsigned count:{0u,3u,4u,128u}){
            HesManifestIndex index(m,count);
            for(unsigned i=0;i<=n;i++){
                const uint64_t key=i==n?UINT64_MAX:m.entries[i].vm_handle;
                unsigned cursor=0;
                for(unsigned j=index.first(key);j<n;j=index.next(j)){
                    if(m.entries[j].vm_handle!=key)continue;
                    while(cursor<n && m.entries[cursor].vm_handle!=key)++cursor;
                    assert(j==cursor++);
                }
                while(cursor<n)assert(m.entries[cursor++].vm_handle!=key);
            }
        }
    }
    for(unsigned i=0;i<m.count;i++)m.entries[i].vm_handle=i+1;
    HesManifestIndex index(m,128);
    unsigned probes=0;
    for(unsigned k=1;k<=128;k++)
        for(unsigned j=index.first(k);j<m.count;j=index.next(j))++probes;
    assert(probes<128*m.count/8);
    printf("128 mappings x %u distinct handles: %u candidates instead of %u\n",
           m.count,probes,128*m.count);
}

using IOReturn=int;
using thread_call_t=void *;
using thread_call_param_t=void *;
using event_t=void *;
enum { NSEC_PER_USEC=1000, THREAD_UNINT=1, THREAD_WAITING=2, THREAD_AWAKENED=3,
       THREAD_TIMED_OUT=4, THREAD_CONTINUE_NULL=0 };
static bool deliverAtArm,deliverAtBlock,registered,woken;
static uint64_t until;
static unsigned directWakes,clears;
static bool locked,claimed,masked=true,enabled,pending,asserted,failAttach,failClaim;
static int result;
static unsigned reads,samples,sleeps,immediate,wakes;
static uint64_t nowUs=100,deadline;
static void (*callback)(void *);
static void *context;
struct Submit {
    bool poisoned()const{return false;}
    bool fencePending(uint32_t f){assert(locked);++reads;return pending && f>=50;}
} submit;
struct Global {
    struct Clock {void *cookie=nullptr;uint64_t now_us(void *){return nowUs;}} clock;
    bool published=true,retire_in_flight=false;
    int lock=1;
    Submit *submit=&::submit;
} g;
static void IOLockLock(int){assert(!locked);locked=true;}
static bool IOLockTryLock(int n){if(locked)return false;IOLockLock(n);return true;}
static void IOLockUnlock(int){assert(locked);locked=false;}
static void IOLockWakeup(int,void *,bool){assert(locked);++wakes;}
static void IOLockSleepDeadline(int,void *,uint64_t dl,int){
    assert(locked && dl>nowUs && dl<=nowUs+250);++sleeps;nowUs=dl;
}
static void thread_wakeup(event_t){
    ++directWakes;
    if(registered)woken=true;
}
static int assert_wait_deadline(event_t,int how,uint64_t dl){
    assert(locked && !registered && how==THREAD_UNINT && dl>nowUs && dl<=nowUs+2000);
    until=dl;
    if(deliverAtArm)callback(context);
    registered=true;
    return THREAD_WAITING;
}
static int current_thread(){return 1;}
static int clear_wait(int which,int why){
    assert(locked && registered && which==1 && why==THREAD_AWAKENED);
    registered=woken=false;++clears;
    return 0;
}
static int thread_block(int){
    assert(!locked && registered);
    ++sleeps;
    if(deliverAtBlock){nowUs+=19;callback(context);nowUs+=5;}
    registered=false;
    if(woken){woken=false;return THREAD_AWAKENED;}
    nowUs=until;
    return THREAD_TIMED_OUT;
}
static void clock_interval_to_deadline(unsigned us,int,uint64_t *dl){*dl=nowUs+us;}
static void thread_call_enter_delayed(void *,uint64_t dl){deadline=dl;}
static void thread_call_enter(void *){++immediate;}
static void PE_parse_boot_argn(const char *,void *,unsigned){}
static void hes_record(const char *){}
static uint64_t mach_absolute_time(){return nowUs;}
static uint64_t hes_async_stats[13];
static bool hesGmuPending(){return pending;}
static int hesGmuProgress(bool);
static unsigned softwarePasses;
static void fencePass(bool periodic){
    assert(!locked && !pending && !periodic);
    ++softwarePasses;
}
static bool waitRetireIdleLockedDeadline(uint64_t end){
    assert(locked && g.retire_in_flight && nowUs<end);
    g.retire_in_flight=false;
    return true;
}
using IOSimpleLock=bool;
using IOInterruptState=unsigned;
static IOSimpleLock hfiLock;
static IOSimpleLock *IOSimpleLockAlloc(){return &hfiLock;}
static void IOSimpleLockFree(IOSimpleLock *l){assert(!*l);}
static IOInterruptState IOSimpleLockLockDisableInterrupt(IOSimpleLock *l){assert(!*l);*l=true;return 1;}
static void IOSimpleLockUnlockEnableInterrupt(IOSimpleLock *l,IOInterruptState s){assert(*l && s==1);*l=false;}
#define HES_GMU_SINGLE_POLL 1
#include "gmu_worker.inc"
#include "probe.inc"
static int hesGmuProgress(bool join){
    assert(!join && locked);
    if(!pending)return 1;
    ++samples;
    if(result){pending=false;hesGmuWake(result>0);}
    return result;
}
extern "C" int armcpu_spi_claim(uint32_t n,void *,bool on){
    assert(n==336);if(failClaim)return 0;claimed=on;return 1;
}
extern "C" int armcpu_spi_attach(uint32_t n,bool edge,void (*fn)(void *),void *ctx,uint32_t *route,uint64_t *){
    assert(n==336 && !edge && claimed);
    if(failAttach)return 1;
    callback=fn;context=ctx;*route=0xa003;return 0;
}
extern "C" int armcpu_spi_mask(uint32_t n,bool off){assert(n==336 && claimed);masked=off;return 0;}
extern "C" bool hesGmuMessageIrq(bool on){enabled=on;return true;}
extern "C" int hesGmuMessageState(){return asserted;}
static void arm(unsigned id){
    pending=true;result=0;IOLockLock(1);hesGmuArm(id);IOLockUnlock(1);
}
static void finish(){result=1;hesCompletionCall(nullptr,nullptr);assert(!pending && !locked);}
int main(){
    checkPrivateGrowth();
    checkPages();
    checkScanoutAudit();
    checkClient();
    checkValidated();
    checkIndex();
    hesCompletion=&g;
    assert(hesGmuCanDefer() && hesWaitForProducer(g.published,true));
    IOLockLock(g.lock);
    g.retire_in_flight=true;
    assert(hesWaitForProducer(g.published,false) && !g.retire_in_flight);
    assert(!hesWaitForProducer(g.retire_in_flight,true) && !hesProducers.pick());
    IOLockUnlock(g.lock);
    {
        HesAdmission q{};
        HesAdmission::Ticket app,second,cancelled,ws[3];
        q.join(app,false);q.join(cancelled,false);q.join(second,false);
        for(auto &t:ws)q.join(t,true);
        q.leave(cancelled,false);
        assert(q.pick()==&ws[0]);q.leave(ws[0],true);
        assert(q.pick()==&ws[1]);q.leave(ws[1],true);
        assert(q.pick()==&app);q.leave(app,true);
        assert(q.pick()==&ws[2]);q.leave(ws[2],false);
        assert(q.pick()==&second);q.leave(second,true);
        assert(!q.pick() && !q.consecutive);
        HesAdmission::Ticket bg[2],extra,visible;
        q.join(bg[0],false,true);q.join(bg[1],false,true);
        q.join(visible,false);
        for(auto &t:ws)q.join(t,true);
        q.join(extra,true);
        for(auto *t:{&ws[0],&ws[1],&visible,&ws[2],&bg[0],&extra,&bg[1]}){
            assert(q.pick()==t);q.leave(*t,true);
        }
        assert(!q.pick() && !q.consecutive && !q.foreground);
        q.join(bg[0],false,true);q.join(visible,false);
        q.leave(visible,false);
        assert(q.pick()==&bg[0] && !q.foreground);
        q.leave(bg[0],false);assert(!q.pick());
    }
    failClaim=true;arm(1);assert(!enabled && deadline==225);finish();
    hesHfiIrq={};failClaim=false;failAttach=true;arm(2);assert(!claimed && !enabled);finish();
    hesHfiIrq={};failAttach=false;
    for(unsigned f=50;f<58;++f){
        arm(f);assert(enabled && !masked && !hesHfiIrq.qualified);
        bool nap=false;
        assert(fencePending(f,0,nowUs,10000,nap) && !nap && !reads);
        const auto before=samples;
        nowUs+=20;hesCompletionCall(nullptr,nullptr);
        assert(samples==before && deadline==nowUs+105);
        asserted=true;callback(context);
        assert(masked && immediate==f-49 && pending);
        finish();
    }
    arm(58);assert(hesHfiIrq.qualified && deadline==nowUs+2000);
    bool nap=false;
    assert(!fencePending(49,0,nowUs,10000,nap) && reads==1 && !nap);
    assert(fencePending(58,nowUs-15,15,10000,nap) && !nap);
    assert(fencePending(58,nowUs-50,50,80,nap) && !nap);
    deliverAtBlock=true;
    assert(fencePending(58,nowUs-50,50,10000,nap) && nap && sleeps==1);
    assert(!locked && pending && !registered && immediate==8 && directWakes==1);
    assert(hesHfiIrq.direct && !hesHfiIrq.waitingFence);
    deliverAtBlock=false;
    finish();
    assert(hes_hfi_stats[0]==9 && hes_hfi_stats[2]==5 && hes_hfi_stats[3]==1);
    arm(59);
    deliverAtArm=true;nap=false;
    assert(fencePending(59,nowUs-50,50,10000,nap) && nap && sleeps==1);
    assert(!registered && pending && clears==1 && directWakes==2 && !hesHfiIrq.waiters);
    deliverAtArm=false;finish();
    arm(60);nap=false;
    const auto beforeTimeout=nowUs;
    assert(fencePending(60,nowUs-50,50,200,nap) && nap && sleeps==2);
    assert(nowUs-beforeTimeout==130);
    // A silent line must revoke sleep eligibility even if the timer succeeds.
    finish();assert(!hesHfiIrq.qualified && masked);
    for(unsigned id=61;id<68;++id){
        arm(id);asserted=false;callback(context);finish();
    }
    assert(!enabled && masked && immediate==8 && wakes==20 && softwarePasses==20);
    arm(68);assert(!enabled && deadline==nowUs+125);
    result=-1;assert(!fencePending(68,0,nowUs,10000,nap) && !pending);
    puts("HES HFI ownership, IRQ observation, timeout fallback and retirement OK");
}
