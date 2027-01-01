extern "C++" {
#include "../ufs/canoe_snoop.h"
}
extern "C" void hesWideRelease(unsigned);
static hesufs::RootSnoop hesRootSnoop;
static inline void hesRootFence(){__asm__ volatile("dsb sy" ::: "memory");}
// Both destinations use the same dispatch, completion and retry policy.
static unsigned hesEnqueueRoot(unsigned lba,unsigned pages,uint64_t client,bool &failed,
                               const uint8_t *ref=nullptr,uint8_t mask=0){
    if(ref && (client || pages!=1 || !mask || !hesRootMemory.ready))return hesufs::CanoePool::slots;
    auto &s=dispatchIO;
    IOLockLock(s.gate);
    const unsigned id=s.pool.submitRoot(lba,pages,client);
    if(id>=s.pool.slots){
        failed=s.pool.failed;
        IOLockUnlock(s.gate);
        return s.pool.slots;
    }
    if(ref){
        // A one-page, non-client command owns exactly one pinned slot.
        // The dispatch gate keeps the command invisible to both lanes.
        auto *probe=hesRootMemory.va[__builtin_ctz(s.pool.job[id].rootMask)];
        hesufs::RootSnoop::dirty(probe,ref,mask);
        __asm__ volatile("dsb sy" ::: "memory");
    }
    if(!s.running){s.running=true;thread_call_enter(s.worker);}
    else if(s.acceptPeer)s.launchPeer();
    else if(s.waiting)IOLockWakeup(s.gate,&s.joined,true);
    IOLockUnlock(s.gate);
    return id;
}
// Private verified-root pool. Stages remain pinned for the life of this
// boot. Only the consumer holding the Ready tag can return them.
extern "C" int hesRootAcquire(unsigned lba,unsigned pages,const unsigned char **out,unsigned *tag){
    using R=hesufs::RootRead;
    auto &s=dispatchIO;
    if(!out || !tag || !hesWideLimit() || !hesRootMemory.ready ||
       !hesUfsDomain.attached() || !R::allowed(lba,pages) || !diskIO.stride)return 0;
    const auto begin=hesDeviceClock();
    bool failed=false;
    const unsigned id=hesEnqueueRoot(lba,pages,0,failed);
    if(id>=s.pool.slots)return failed?-1:0;
    unsigned mask=s.pool.job[id].rootMask;
    // After submission an error can never fall through to a second read.
    // A failed command poisons its slots for the rest of this boot.
    if(!hesWaitSlot(id,true))return -1;
    const auto complete=hesDeviceClock();
    for(unsigned k=0,left=pages;left;++k){
        const unsigned bytes=(left<R::prdPages?left:R::prdPages)*R::page;
        auto p=hesRootMemory.va[__builtin_ctz(mask)];
        // Ready records the device's CQ completion. Only invalidate these
        // dedicated cache lines. CPU readers never dirty the payload.
        for(unsigned i=0;i<bytes;i+=diskIO.stride)
            __asm__ volatile("dc ivac, %0"::"r"(p+i):"memory");
        out[k]=p;
        mask&=mask-1;
        left-=bytes/R::page;
    }
    __asm__ volatile("dsb sy" ::: "memory");
    *tag=id;
    static unsigned reads,blocks,wide;
    static uint64_t ticks,invalidates;
    __atomic_add_fetch(&ticks,complete-begin,__ATOMIC_RELAXED);
    __atomic_add_fetch(&invalidates,hesDeviceClock()-complete,__ATOMIC_RELAXED);
    __atomic_add_fetch(&blocks,pages,__ATOMIC_RELAXED);
    if(pages>2*s.pool.width)__atomic_add_fetch(&wide,1u,__ATOMIC_RELAXED);
    unsigned n=__atomic_add_fetch(&reads,1u,__ATOMIC_RELAXED);
    if(!(n&(n-1)) || !(n&4095u)){
        char line[112];
        snprintf(line,sizeof line,"MARK ROOT READ n=%u pages=%u wide=%u wait_us=%llu inv_us=%llu",n,
            __atomic_load_n(&blocks,__ATOMIC_RELAXED),__atomic_load_n(&wide,__ATOMIC_RELAXED),
            __atomic_load_n(&ticks,__ATOMIC_RELAXED)*10/192,
            __atomic_load_n(&invalidates,__ATOMIC_RELAXED)*10/192);
        hes_record(line);
    }
    return 1;
}

static void hesRootInvalidate(const void *base){
    const auto p=reinterpret_cast<uintptr_t>(base);
    for(unsigned i=0;i<4096;i+=diskIO.stride)
        __asm__ volatile("dc ivac, %0"::"r"(p+i):"memory");
}
// The caller has pinned every whole page and relinquished CPU writes
// before submitting the READ. Never write back stale lines after DMA.
static void hesRootReadback(unsigned char *const *va,unsigned n){
    for(unsigned i=0;i<n;i++)hesRootInvalidate(va[i]);
    hesRootFence();
}
// Run once after a normal read passed the pinned table and page checks.
// Fixed pool and client mappings both use the same CB0 WB-IS leaf flags.
// No unverified data is delivered or used to establish the reference.
extern "C" void hesRootProof(unsigned lba,const unsigned char *ref){
    if(!ref || !hesufs::RootRead::allowed(lba,1) || !hesRootMemory.ready ||
       !hesUfsDomain.attached() || !diskIO.stride)return;
    unsigned result=hesRootSnoop.prove([&](uint8_t mask)->unsigned{
        if(!hesUfsDomain.attached())return 1;
        bool failed=false;
        const unsigned id=hesEnqueueRoot(lba,1,0,failed,ref,mask);
        if(id>=hesufs::CanoePool::slots)return failed?2:3;
        if(!hesWaitSlot(id,true))return 4; // an uncertain tag remains quarantined
        const auto bits=dispatchIO.pool.job[id].rootMask;
        auto *probe=hesRootMemory.va[__builtin_ctz(bits)];
        __asm__ volatile("dsb sy" ::: "memory");
        const bool snooped=!__builtin_memcmp(probe,ref,4096);
        // Discard any dirty test lines while the pool slot is still ours.
        // Independently check that memory matches after invalidation too.
        hesRootInvalidate(probe);
        __asm__ volatile("dsb sy" ::: "memory");
        const bool memory=!__builtin_memcmp(probe,ref,4096);
        hesWideRelease(id);
        return !snooped?5:!memory?6:!hesUfsDomain.attached()?7:0;
    });
    if(result){
        char note[48];
        snprintf(note,sizeof(note),"MARK ROOT SNOOP %u",result);
        hes_record(note);
    }
}
// A first mismatch permanently restores explicit maintenance. Recheck
// every completed page without issuing another READ or relaxing a pin.
extern "C" void hesRootRecover(hesufs::RootRead::Scratch *work,unsigned n){
    if(hesRootSnoop.disable())hes_record("MARK ROOT SNOOP 3");
    hesRootReadback(work->va,n);
}
