// Exercise the real producer policy against the transaction and flip logic.
#include "../gpu/HesScanoutGuard.h"
HesScanoutGuard hesScanout{};
using Guard=HesScanoutGuard;
static_assert(Guard::Pages==HalfPages);
struct TestSpan { uint64_t physical,bytes; };
struct TestGpu {
    TestSpan spans_[4];
    unsigned count=1;
    bool cached=false,quarantine=false,owned=false;
    uint64_t length=HalfBytes;
    uint64_t bytes()const{return length;}
    const TestSpan *spans()const{return spans_;}
    unsigned spanCount()const{return count;}
    bool imported()const{return !owned;}
    bool holdsCpuLines(bool audit)const{assert(audit);return cached;}
    bool quarantined()const{return quarantine;}
};
static unsigned fence,retired,recovery,done[2],copies,detaches,woken;
static bool copyOK=true;
static unsigned bgraReads;
#ifdef HES_GPU_PRESENT
static bool useGpu,refuseGpu,producerBusy;
static unsigned gpuCopies;
static IOMemoryDescriptor gpuTarget[3];
extern "C" bool hes_gpu_copy(IOMemoryDescriptor *source,bool half,unsigned n,IOMemoryDescriptor **target,bool *pending){
    assert(useGpu && n<3 && !queued.next);
    const unsigned address=addr(privateDpuSlot(n));
    assert(front!=address && overlap.held!=address);
    if(overlap.held){
        unsigned leases;
        assert(rotationPair(half,leases));
    }
    assert(source && source->getLength()==(half?HalfBytes:Bytes));
    *pending=producerBusy;
    if(refuseGpu || producerBusy)return false;
    ++gpuCopies;
    gpuTarget[n].length=HalfBytes;
    *target=&gpuTarget[n];
    return true;
}
#endif
static void flush_dcache64(uintptr_t va,unsigned len,int phys){
    assert(!wide && !phys && va && len==Bytes && hesScanout.busy(hesScanout.blocked));
    ++bgraReads;
}
static bool native_legacy_copy_pixels(volatile void *dst,uint64_t bytes,unsigned pitch,const void *src,
                                      uint64_t len,unsigned stride,unsigned w,unsigned h){
    assert(dst && src && bytes==Bytes && pitch==Stride && len==Bytes && stride==Stride);
    assert(w==W && h==H && !wide && bgraReads && hesScanout.busy(hesScanout.blocked));
    ++copies;return copyOK;
}
static bool probeBusy;
extern "C" bool hes_scanout_no_writer(){
    return !probeBusy && !hesScanout.proof && !hesScanout.draft &&
           !hesScanout.live[0] && !hesScanout.live[1] && !hesScanout.live[2] &&
           (!hesScanout.reason || hesScanout.reason==Guard::NoWriter);
}
static void produce(const TestGpu &m){
    hesScanout.begin();
    assert(hesScanout.writer(m,true));
    ++fence;
    hesScanout.issued(true,0,fence,recovery);
    retired=done[0]=fence;
}
extern "C" unsigned hes_scanout_claim(unsigned slot,const uint64_t *ptes,unsigned n,void *t,uint32_t *id){
    const auto rc=hesScanout.claim(slot,ptes,n,recovery,fence,retired,done,t);
    if(!rc)*id=fence;
    return rc;
}
extern "C" void hes_scanout_release(unsigned slot){
    assert(slot<Guard::Leases && hesScanout.live[slot]);
    unsigned holders=0;
    for(unsigned i=2;i<kSlots;++i)if(slots[i].leased && slots[i].lease==slot){
        assert(front!=addr(i) && overlap.held!=addr(i));++holders;
    }
    assert(holders==1);
    woken+=hesScanout.release(slot);
}
extern "C" bool hes_scanout_requested(unsigned slot){
    assert(hesScanout.live[slot]);return hesScanout.live[slot]->requested;
}
extern "C" void hes_scanout_detach(void *t){
    assert(t);++detaches;
    if(hesScanout.timer==t)hesScanout.timer=nullptr;
}
constexpr int kIOMapAnywhere=1,kIOMapReadOnly=2,kIOMapCopybackCache=4;
int hes_sync_fp16(uintptr_t va,size_t count){
    assert(va && count==HalfBytes && wide);return copyOK;
}
bool convertHalfRows(uint32_t *dst,uint64_t bytes,unsigned pitch,const void *src,
                     uint64_t len,unsigned stride,unsigned w,unsigned h,unsigned timing,bool fast){
    assert(dst && src && bytes==Bytes && pitch==Stride && len==HalfBytes && stride==HalfStride);
    assert(w==W && h==H && !timing && fast && wide && hesScanout.busy(hesScanout.blocked));
    ++copies;return true;
}
struct Flow {void reset(){}} hesFlow;
#ifdef HES_QUEUED_SCANOUT
#include "queued-scanout.inc"
#endif
static void proofTests(){
#ifdef HES_QUEUED_SCANOUT
    queuedProofTests();
#endif
    static_assert(Guard::fullWrite(Bytes,0,Pages) && Guard::fullWrite(HalfBytes,0,HalfPages));
    static_assert(!Guard::fullWrite(HalfBytes,0,Pages) && !Guard::fullWrite(Bytes,1,Pages));
    static_assert(!Guard::fullWrite(Bytes,0,Pages-1) && !Guard::fullWrite(Bytes,0,HalfPages));
    auto &g=hesScanout;
    uint64_t p[HalfPages]{};
    const uint64_t a=0x562000000,b=0x853000000;
    for(unsigned i=0;i<HalfPages;i++)p[i]=leafEntry(a+i*4096ull);
    TestGpu full{{{a,HalfBytes}}};
    {
        static Guard::Buffer set{};
        assert(set.capture(full));
        // A folded bit must not cause a conflict by itself. The last
        // fractional group must still protect the very last real page.
        TestGpu m{{{a+(1ull<<34),HalfBytes}}};
        assert(!set.overlaps(m));
        m.spans_[0].physical=a+HalfBytes;
        assert(!set.overlaps(m));
        m.spans_[0].physical-=4096;
        assert(set.overlaps(m));
        m.spans_[0].physical=a-HalfBytes+4096;
        assert(set.overlaps(m));
        m={{{b,HalfBytes-8192},{a+137*4096,4096},{b+HalfBytes-4096,4096}},3};
        assert(set.overlaps(m));
        m.spans_[1].physical=b+HalfBytes-8192;
        assert(!set.overlaps(m));
        m.spans_[2].bytes=2048;assert(set.overlaps(m));
        m.spans_[2].bytes=4096;m.spans_[1].physical=1ull<<40;
        assert(set.overlaps(m));
        m.spans_[1].physical=(1ull<<40)-4096;
        assert(!set.overlaps(m));
        assert(set.capture(m) && !set.overlaps(full) && set.overlaps(m));
    }
    auto claim=[&](unsigned k=0){return g.claim(k,p,HalfPages,recovery,fence,retired,done,&g);};
    assert(claim()==Guard::NoWriter);
    full.cached=true;produce(full);assert(claim()==Guard::NotPublished);
    full.cached=false;full.quarantine=true;produce(full);assert(claim()==Guard::NotPublished);
    full.quarantine=false;produce(full);p[754]^=4096;assert(claim()==Guard::NotExact);p[754]^=4096;
    p[674]&=~3ull;assert(claim()==Guard::NotExact);p[674]|=3;
    --retired;assert(claim()==Guard::InFlight);++retired;
    --done[0];assert(claim()==Guard::InFlight);++done[0];
    ++recovery;assert(claim()==Guard::Changed);--recovery;
    g.begin();assert(g.writer(full,true));g.issued(false,0,++fence,0);
    assert(claim()==Guard::NoWriter);
    TestGpu bad{{{a,4096},{a,HalfBytes-4096}},2};
    produce(bad);assert(claim()==Guard::NotExact);
    bad.spans_[1].physical=b+123;produce(bad);assert(claim()==Guard::NotExact);
    bad.spans_[1].physical=(1ull<<40)-4096;produce(bad);assert(claim()==Guard::NotExact);
    bad.spans_[1].physical=b;bad.spans_[0].bytes=0;produce(bad);assert(claim()==Guard::NotExact);
    produce(full);assert(claim()==Guard::Accepted);
    const auto key=g.live[0]->key;
    TestGpu partial{{{b,8192},{a+273*4096,4096},{b+8192,4096}},3};
    partial.length=16384;
    g.begin();assert(!g.writer(partial,false) && g.blocked==key && g.busy(key));
    assert(!g.unknown() && g.blocked==key);
    g.resetProof();assert(g.busy(key));
    assert(g.release(0) && !g.busy(key));
    produce(full);assert(claim()==Guard::Accepted && g.live[0]->key!=key);
    assert(!g.busy(key) && !g.release(0));
    // A pending job may be ignored only after a contiguous proof of disjoint
    // writes. The producer, its ring and previous jobs still have to retire.
    TestGpu independent{{{b,HalfBytes}}};
    auto later=[&](bool inspect=true,unsigned ring=0,unsigned epoch=0){
        g.begin();
        assert(g.writer(independent,false));
        if(inspect)g.checkedManifest();
        g.issued(true,ring,++fence,recovery+epoch);
    };
    static_assert(sizeof(Guard::Buffer)==sizeof(uint32_t)*(Guard::Pages+Guard::Buckets)+4096+32);
    produce(full);later();
    --retired;assert(claim()==Guard::InFlight);++retired;
    --done[0];assert(claim()==Guard::InFlight);++done[0];
    p[53]^=4096;assert(claim()==Guard::NotExact);p[53]^=4096;
    assert(claim()==Guard::Accepted && !g.release(0));
    produce(full);for(unsigned i=0;i<8;i++)later();
    assert(claim()==Guard::Accepted && !g.release(0));
    produce(full);later(false);later();assert(claim()==Guard::InFlight);
    produce(full);later(true,1);later();assert(claim()==Guard::InFlight);
    produce(full);later(true,0,1);assert(claim()==Guard::InFlight);
    produce(full);++fence;later();assert(claim()==Guard::InFlight);
    produce(full);later();g.begin();assert(g.writer(partial,false));
    g.checkedManifest();g.issued(true,0,++fence,recovery);assert(!g.proof);
    produce(full);later();g.begin();assert(g.unknown());g.checkedManifest();
    g.issued(true,0,++fence,recovery);assert(!g.proof);
    produce(full);later();g.begin();g.checkedManifest();
    g.issued(false,0,++fence,recovery);assert(!g.proof);
    // Only the exact count of globally unknown, locally checked issues
    // can accompany the original writer. All earlier GPU checks still apply.
    auto isolated=[&](unsigned ring=0,unsigned epoch=0,bool check=true){
        g.begin();assert(g.writer(independent,false));
        if(check)g.checkedManifest();
        g.issued(false,ring,++fence,recovery+epoch,true);
    };
    produce(full);isolated();later();isolated();
    assert(g.matchesHistory(2,fence) && !g.matchesHistory(1,fence) &&
           !g.matchesHistory(3,fence) && !g.matchesHistory(2,fence+1));
    --retired;assert(claim()==Guard::InFlight);++retired;
    p[200]^=4096;assert(claim()==Guard::NotExact);p[200]^=4096;
    assert(claim()==Guard::Accepted && !g.release(0) && !g.auditedTail);
    produce(full);isolated(1);assert(!g.proof);
    produce(full);isolated(0,1);assert(!g.proof);
    produce(full);isolated(0,0,false);assert(!g.proof);
    produce(full);++fence;isolated();assert(!g.proof);
    produce(full);isolated();later(false);assert(!g.proof);
    produce(full);isolated();g.begin();assert(g.writer(partial,false));g.checkedManifest();
    g.issued(false,0,++fence,recovery,true);assert(!g.proof);
    produce(full);for(unsigned i=0;i<8;i++)isolated();
    assert(g.matchesHistory(8,fence));isolated();assert(!g.proof);
    produce(full);isolated();g.resetProof();assert(!g.matchesHistory(1,fence));
    // No stale provenance after an interior write, incomplete job or reset.
    produce(full);g.begin();assert(g.writer(partial,false));g.issued(true,0,++fence,0);
    assert(!g.proof);
    produce(full);g.begin();assert(g.unknown());assert(!g.proof);
    produce(full);g.resetProof();assert(!g.proof);
    produce(full);fence+=9;assert(claim()==Guard::Changed);
    g.begin();assert(g.writer(full,true) && g.writer(full,true));
    g.issued(true,0,++fence,0);assert(!g.proof);
    // A cached B may be reused beside a pinned A, even across a change
    // in scatter boundaries. The new generation still needs its own fence.
    produce(full);assert(claim()==Guard::Accepted);
    auto *front=g.live[0];
    TestGpu other{{{b,HalfBytes}}};
    for(unsigned i=0;i<HalfPages;i++)p[i]=leafEntry(b+i*4096ull);
    produce(other);assert(claim(1)==Guard::Accepted);
    auto *prev=g.live[1];
    auto oldKey=prev->key;
    assert(prev->separate(*front) && !g.release(1));
    TestGpu split{{{b,4096},{b+4096,HalfBytes-4096}},2};
    produce(split);assert(g.proof==prev && prev->separate(*front));
    --done[0];assert(claim(1)==Guard::InFlight);++done[0];
    p[42]^=4096;assert(claim(1)==Guard::NotExact);p[42]^=4096;
    assert(claim(1)==Guard::Accepted && prev->key!=oldKey && !g.busy(oldKey));
    assert(!g.release(1));
    TestGpu changed{{{b,4096},{a+8192,4096},{b+8192,HalfBytes-8192}},3};
    assert(!prev->samePages(changed));
    g.begin();assert(!g.writer(changed,true) && g.blocked==front->key);
    assert(g.release(0));
    // Replacing even one side must invalidate the old non-overlap proof.
    assert(prev->capture(changed) && !prev->separate(*front));
    assert(prev->overlaps(full));
    changed.spans_[1].physical+=1;
    assert(!prev->samePages(changed) && !prev->capture(changed) && !prev->pages);
    g.resetProof();
}
