// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "HesRsc.h"
namespace {
struct HesRscOwner {
    IOLock *writer;
    IOLock *gcc;
    IOSimpleLock *interrupt;
    hes::rsc::Active active;
};
HesRscOwner *rscOwner;
static HesRscOwner *getRscOwner(){
    auto *p=__atomic_load_n(&rscOwner,__ATOMIC_ACQUIRE);
    if(p)return p;
    auto *q=IOMallocType(HesRscOwner);
    if(!q)return nullptr;
    *q={IOLockAlloc(),IOLockAlloc(),IOSimpleLockAlloc(),{}};
    if(q->writer && q->gcc && q->interrupt &&
       __atomic_compare_exchange_n(&rscOwner,&p,q,false,__ATOMIC_RELEASE,__ATOMIC_ACQUIRE))
        return q;
    if(q->writer)IOLockFree(q->writer);
    if(q->gcc)IOLockFree(q->gcc);
    if(q->interrupt)IOSimpleLockFree(q->interrupt);
    IOFreeType(q,HesRscOwner);
    return p;
}
} // namespace
// GCC APCS votes are bits of a shared register. WCD and the FS19 hub
// use disjoint masks of the very same word. Keep the change and the
// snapshot of what we actually added in a single critical section.
extern "C" bool hes_gcc_update(uintptr_t base,unsigned off,unsigned mask,
                               unsigned bits,unsigned *added){
    if(!base || (base&3) || (off!=8 && off!=0x18) || (bits&~mask))return false;
    auto *owner=getRscOwner();
    if(!owner)return false;
    IOLockLock(owner->gcc);
    auto *reg=reinterpret_cast<volatile unsigned *>(base+off);
    const unsigned before=*reg;
    if(before!=~0u){
        if(added)*added|=bits&~before;
        if((before&mask)!=bits)*reg=(before&~mask)|bits;
        __asm__ volatile("dsb sy" ::: "memory");
    }
    const unsigned after=before==~0u?before:*reg;
    IOLockUnlock(owner->gcc);
    return after!=~0u && (after&mask)==bits;
}
namespace {
struct RscPort {
    volatile uint32_t *regs;
    IOSimpleLock *lock;
    unsigned read(unsigned off){
        const unsigned v=regs[off/4];
        __asm__ volatile("dsb oshld" ::: "memory");
        return v;
    }
    void write(unsigned off,unsigned v){
        regs[off/4]=v;
        __asm__ volatile("dsb sy" ::: "memory");
    }
    void delay(){IODelay(10);}
    void arm(hes::rsc::Active &a,bool start){
        const auto flags=IOSimpleLockLockDisableInterrupt(lock);
        a.ack=0;a.busy=start;
        IOSimpleLockUnlockEnableInterrupt(lock,flags);
    }
    bool completed(hes::rsc::Active &a){
        const auto flags=IOSimpleLockLockDisableInterrupt(lock);
        a.service(*this);
        const bool done=a.ack;
        IOSimpleLockUnlockEnableInterrupt(lock,flags);
        return done;
    }
};
}
extern "C" bool hes_rsc_vote(volatile uint32_t *regs,const unsigned *addr,
                            const unsigned *value,unsigned count){
    auto *p=getRscOwner();
    if(!regs || !p)return false;
    RscPort io{regs,p->interrupt};
    IOLockLock(p->writer);
    const bool ok=p->active.vote(io,addr,value,count);
    IOLockUnlock(p->writer);
    return ok;
}
extern "C" HesRscResult hes_rsc_raise(volatile uint32_t *regs,unsigned addr,
                                      unsigned request,HesRscKind kind){
    auto *p=getRscOwner();
    if(!regs || !p)return HesRscResult::Error;
    RscPort io{regs,p->interrupt};
    IOLockLock(p->writer);
    const auto result=p->active.raise(io,addr,request,kind);
    IOLockUnlock(p->writer);
    return result;
}
extern "C" bool hes_rsc_enable_dsp(volatile void *regs){
    auto *p=getRscOwner();
    if(!p || !regs)return false;
    RscPort io{static_cast<volatile uint32_t *>(regs),p->interrupt};
    IOLockLock(p->writer);
    const bool ok=hes::rsc::Active::enable(io,2);
    IOLockUnlock(p->writer);
    return ok;
}
extern "C" void hes_rsc_irq(volatile void *regs){
    auto *p=__atomic_load_n(&rscOwner,__ATOMIC_ACQUIRE);
    if(!p || !regs)return;
    RscPort io{static_cast<volatile uint32_t *>(regs),p->interrupt};
    (void)io.completed(p->active);
}
