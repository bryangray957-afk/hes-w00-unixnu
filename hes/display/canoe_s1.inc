extern "C++" {
#include "../ufs/context-io.h"
#include "../ufs/canoe_s1.h"
#include <IOKit/IOBufferMemoryDescriptor.h>
#include <kern/task.h>
#if defined(HES_UFS_DATA) || defined(HES_ROOT_STAGE)
struct HesStageMemory {
#ifdef HES_ROOT_STAGE
    using C=hesufs::RootRead;
    using Map=hesufs::FixedMap<C>;
#else
    using C=hesstore::DataCommand;
    using Map=hesstore::DataMap;
#endif
    IOBufferMemoryDescriptor *pin[C::count]{};
    uint8_t *va[C::count]{};
    bool ready=false;
    void prepare(uint64_t *table,uint64_t root,unsigned base,uint64_t rings,unsigned ringBytes){
#ifdef HES_ROOT_STAGE
        if(!rings)return;
#else
        unsigned mode=0,reset=0;
        if(!rings || !PE_parse_boot_argn("hes-data",&mode,sizeof mode) || mode!=2 ||
           PE_parse_boot_argn("data-reset",&reset,sizeof reset))return;
#endif
        unsigned prepared=0;
        for(unsigned i=0;i<C::count;i++){
            IOBufferMemoryDescriptor *p=IOBufferMemoryDescriptor::inTaskWithPhysicalMask(kernel_task,
                IOOptionBits(kIODirectionInOut),C::stride,0x0000000ffffff000ull);
            if(!p)break;
            if(p->prepare()!=kIOReturnSuccess){p->release();break;}
            pin[i]=p;
            va[i]=static_cast<uint8_t *>(p->getBytesNoCopy());
            if(!va[i] || (uintptr_t(va[i])&4095) || p->getLength()!=C::stride)break;
            __builtin_memset(va[i],0,C::stride);
            ++prepared;
        }
        if(prepared==C::count && Map::install(table,root,base,rings,ringBytes,[&](unsigned n,unsigned j){
               IOByteCount bytes=0;
               uint64_t pa=pin[n]->getPhysicalSegment(j*4096,&bytes,kIOMemoryMapperNone);
               return bytes<4096?uint64_t(0):pa;
           })){
            ready=true;
            return;
        }
        // No data leaf is linked on failure. The normal root S1 layout
        // remains usable. Successful pins live for the whole boot.
        for(unsigned j=0;j<C::count && pin[j];j++){
            pin[j]->complete();pin[j]->release();
            pin[j]=nullptr;va[j]=nullptr;
        }
    }
};
#ifdef HES_ROOT_STAGE
static HesStageMemory hesRootMemory;
#else
static HesStageMemory hesDataMemory;
#endif
#endif
struct HesUfsDomain : hesufs::ContextIO {
    hesufs::CanoeS1 s1{};
    // Cumulative wall times per calling thread. Waiters can overlap.
    uint64_t cost[4]{}; // descriptor setup, S1 lock wait, install, revoke
#ifdef HES_S1_PAIR_RELEASE
    // The owner keeps the descriptor pinned and still takes the domain lock.
    // Only a lock holder may consume Ready. A reused IOVA can encounter an
    // outstanding answer for its predecessor, in which case it goes solo.
    struct ReturnSlot {
        enum : unsigned { Free, Filling, Ready, Done, Failed };
        unsigned state=Free;
        hesufs::CanoeS1::Mapping mapping{},second{};
        bool dual=false;
        unsigned load() const {return __atomic_load_n(&state,__ATOMIC_ACQUIRE);}
        void store(unsigned v){__atomic_store_n(&state,v,__ATOMIC_RELEASE);}
        bool offer(const hesufs::CanoeS1::Mapping &m,const hesufs::CanoeS1::Mapping *next=nullptr){
            unsigned empty=Free;
            if(!__atomic_compare_exchange_n(&state,&empty,Filling,false,__ATOMIC_ACQUIRE,
                                            __ATOMIC_RELAXED))return false;
            mapping=m;
            dual=next!=nullptr;
            if(dual)second=*next;
            store(Ready);
            return true;
        }
    } returns[hesufs::CanoePool::slots]{};
    enum RevokeCount { Solo, DualPrd, Joined, Answered, Busy, Incomplete, Errors };
    unsigned revokes[7]{};
    void countRevoke(RevokeCount which){__atomic_add_fetch(revokes+which,1u,__ATOMIC_RELAXED);}
    // The first caller to acquire the domain lock can be either a reader
    // or a returning DMA owner. Gather completed commands identically in
    // both directions. Each owner still waits for its own final answer.
    struct Drain {
        using S=hesufs::CanoeS1;
        ReturnSlot *peers[S::maxCommands-1]{};
        const S::Mapping *maps[S::maxJoined-1]{};
        unsigned count=0,extra=0;
        template<class Domain> void collect(Domain &domain,ReturnSlot *first,const S::Mapping *next){
            if(next)maps[extra++]=next;
            if(!first || !domain.attached())return;
            for(auto &slot:domain.returns){
                if(count==S::maxCommands-1 || extra==S::maxJoined-1)break;
                if(&slot==first || slot.load()!=ReturnSlot::Ready)continue;
                // An owner of two PRDs must never receive a partial reply.
                if(slot.dual && extra+2>S::maxJoined-1)continue;
                peers[count++]=&slot;
                maps[extra++]=&slot.mapping;
                if(slot.dual)maps[extra++]=&slot.second;
            }
        }
        template<class Domain> void finish(Domain &domain,bool ok,bool dual){
            for(unsigned i=0;i<count;i++)
                peers[i]->store(ok?ReturnSlot::Done:ReturnSlot::Failed);
            if(!ok)return;
            if(count)__atomic_add_fetch(domain.revokes+Joined,count,__ATOMIC_RELAXED);
            else domain.countRevoke(dual?DualPrd:Solo);
        }
    };
#endif
#ifdef HES_S1_DIAG
    unsigned calls[2]{};
    uint64_t phaseTicks[4]{};
    uint64_t diagClock(){return hesDeviceClock();}
    void diagCharge(hesufs::CanoeS1::Part part,uint64_t begin,uint64_t end){
        // One writer under the existing domain lock, EP0 only reads.
        auto *slot=phaseTicks+part;
        if(end>=begin)__atomic_store_n(slot,__atomic_load_n(slot,__ATOMIC_RELAXED)+(end-begin),__ATOMIC_RELAXED);
    }
    bool diagSnapshot(uint32_t *out,unsigned hz) const {
        if(!hz)return false;
        for(unsigned j=0;j<2;j++)out[j]=__atomic_load_n(calls+j,__ATOMIC_RELAXED);
        // Concurrent waiters exceed 2^32 us within minutes on HES. Reuse
        // F6's accumulated ticks, in ms. Serialized stages retain us precision.
        for(unsigned j=0;j<5;j++){
            auto ticks=__atomic_load_n(j?phaseTicks+j-1:cost+1,__ATOMIC_RELAXED);
            unsigned scale=j?1000000:1000;
            uint64_t seconds=ticks/hz;
            if(seconds>UINT32_MAX/scale)return false;
            uint64_t value=seconds*scale+(ticks%hz)*scale/hz;
            if(value>UINT32_MAX)return false;
            out[2+j]=unsigned(value);
        }
        return true;
    }
#endif
    void charge(unsigned part,uint64_t begin,uint64_t end){
        __atomic_fetch_add(cost+part,end-begin,__ATOMIC_RELAXED);
    }
    IOBufferMemoryDescriptor *pinned=nullptr;
    IOLock *lock=nullptr;
    static unsigned read(uintptr_t a){
        unsigned value=*reinterpret_cast<volatile unsigned *>(a);
        __asm__ volatile("dsb oshld" ::: "memory");
        return value;
    }
    bool contextOwned(unsigned asid){
        auto raw=[](uintptr_t a){return *reinterpret_cast<volatile unsigned *>(a);};
        const uint32_t s800=raw(hesGrPage+0x800);
        const uint32_t sc00=raw(hesGrPage+0xc00);
        const uint32_t s48=raw(hesGrPage+0x48);
        uint32_t g0=0,g800=0;
        readGr1Pair(g0,g800);
        return !asid && s800==0x80000060 && !sc00 && !s48 && g0==0x1f000 && g800==1;
    }
    bool waitUs(unsigned us){IODelay(us);return true;}
    bool quiet(){
        return !read(hesLateHciPage+0x60) && !read(hesLateHciPage+0x58) &&
               !read(hesLateHciPage+0x80) && !read(hesLateHciPage+0x78) &&
               !read(hesLateHciPage+0x300) && !read(hesLateHciPage+0x24) &&
               read(hesLateHciPage+0x20)==0x400 && read(hesLateHciPage+0x34)==1;
    }
    void prepare(unsigned base,uint64_t ext,unsigned bytes){
        if(!hesWideReserved || !hesGrPage || !hesGrAttr || !hesBatchMode ||
           read(hesGrPage+0x28)!=0x5211 || hesOccupancy.failure ||
           !bindPages(0,reinterpret_cast<volatile unsigned *>(hesGrAttr),
                         reinterpret_cast<volatile unsigned *>(hesBatchMode)) ||
           !contextOwned(0)){s1.reason(1);return;}
        lock=IOLockAlloc();
        if(!lock){s1.reason(2);return;}
        constexpr unsigned size=hesufs::CanoeS1::tableCount*4096;
        pinned=IOBufferMemoryDescriptor::inTaskWithPhysicalMask(kernel_task,
            IOOptionBits(kIOMemoryPhysicallyContiguous)|IOOptionBits(kIODirectionInOut),
            size,0x0000000ffffff000ull);
        if(!pinned || pinned->prepare()!=kIOReturnSuccess){
            if(pinned)pinned->release();
            pinned=nullptr;s1.reason(2);return;
        }
        IOByteCount len=0;
        auto pa=pinned->getPhysicalSegment(0,&len,kIOMemoryMapperNone);
        auto va=static_cast<uint64_t *>(pinned->getBytesNoCopy());
        if(va && !(uintptr_t(va)&4095) && len>=size){
            __builtin_memset(va,0,size);
            if(s1.prepare(va,pa,base,ext,bytes)){
#ifdef HES_UFS_DATA
                hesDataMemory.prepare(va,pa,base,ext,bytes);
#elif defined(HES_ROOT_STAGE)
                hesRootMemory.prepare(va,pa,base,ext,bytes);
#endif
                return;
            }
        }
        pinned->complete();pinned->release();pinned=nullptr;s1.reason(3);
    }
    bool attached(){return s1.phase()==s1.Live;}
    bool held(bool full){
        unsigned p=s1.phase();
        if(p==s1.Live){
            if(full)return s1.current(*this);
            // One read fence per MCQ ownership snapshot instead of one
            // per register. A bad control or fault still stops admission.
            uint32_t fsr,control;
            readContextState(control,fsr,nullptr,nullptr);
            if(!(fsr&~0x600u) && control==s1.ctl)return true;
            __atomic_store_n(s1.stats+6,fsr,__ATOMIC_RELAXED);
            return s1.isolate(14);
        }
        return p!=s1.Switching && p!=s1.Isolated &&
               read(hesBatchMode)==s1.original && read(hesBatchMode+0x58)==0x400;
    }
    hesufs::CanoeIova::Result map(const hesufs::CanoePool::Scatter &sg,hesufs::CanoeS1::Mapping &m,
            const hesufs::CanoePool::Scatter *second,hesufs::CanoeS1::Mapping *next){
        auto queued=hesDeviceClock();
        IOLockLock(lock);
        auto begin=hesDeviceClock();
        auto result=s1.map(*this,sg,m,second,next);
        auto end=hesDeviceClock();
        IOLockUnlock(lock);
        charge(1,queued,begin);charge(2,begin,end);
#ifdef HES_S1_DIAG
        __atomic_add_fetch(calls+0,1u,__ATOMIC_RELAXED);
#endif
        return result;
    }
#ifdef HES_ROOT_STAGE
    // Offer only the pinned page list and private index in RootRead::Scratch,
    // never a pointer to the caller's stack. The caller still takes lock
    // before it can enqueue DMA, complete the descriptor or recycle scratch.
    using S1=hesufs::CanoeS1;
    using Iova=hesufs::CanoeIova;
    struct InstallSlot {
        enum : unsigned { Free, Filling, Ready, Done };
        unsigned state=Free;
        S1::RootInstall request{};
        unsigned load() const {return __atomic_load_n(&state,__ATOMIC_ACQUIRE);}
        void store(unsigned v){__atomic_store_n(&state,v,__ATOMIC_RELEASE);}
        bool offer(const S1::RootInstall &in){
            if(load()!=Free)return false;
            unsigned empty=Free;
            if(!__atomic_compare_exchange_n(&state,&empty,Filling,false,__ATOMIC_ACQUIRE,
                                            __ATOMIC_RELAXED))return false;
            request=in;
            store(Ready);
            return true;
        }
    } installs[16]{};
    unsigned rootCalls=0,rootGroups=0,rootPiggyback=0,rootPeers=0,rootReported=0;
    struct Admissions {
        S1::RootGroup group{};
        InstallSlot *slots[S1::maxCommands]{};
        void collect(HesUfsDomain &domain,InstallSlot *skip=nullptr){
            for(auto &slot:domain.installs){
                if(group.count==S1::maxCommands)break;
                if(&slot==skip || slot.load()!=InstallSlot::Ready)continue;
                slots[group.count]=&slot;
                group.item[group.count++]=&slot.request;
            }
        }
        void finish(HesUfsDomain &domain,bool ok,bool mixed){
            // Count replies under the same lock as the publication. A peer
            // can still be sleeping when its pages are already installed.
            domain.rootCalls+=group.count;
            if(ok && group.installed){
                if(mixed)domain.rootPiggyback+=group.installed;
                else {
                    ++domain.rootGroups;
                    domain.rootPeers+=group.installed-1;
                }
            }
            for(unsigned i=0;i<group.count;i++){
                if(!ok){
                    group.item[i]->result=Iova::Quarantined;
                    group.item[i]->mapping={};
                }
                if(slots[i])slots[i]->store(InstallSlot::Done);
            }
        }
    };
    Iova::Result mapRoot(const uint64_t *pa,unsigned n,uint16_t *index,S1::Mapping &m){
        auto queued=hesDeviceClock();
        S1::RootInstall local{pa,n,index};
        InstallSlot *mine=nullptr;
        for(auto &slot:installs){
            if(slot.offer(local)){mine=&slot;break;}
        }
        IOLockLock(lock);
        auto begin=hesDeviceClock();
        auto &self=mine?mine->request:local;
        if(!mine || mine->load()==InstallSlot::Ready){
            Admissions a{};
            a.group.item[a.group.count++]=&self;
            a.collect(*this,mine);
            bool mixed=false;
#ifdef HES_S1_PAIR_RELEASE
            // Only Ready returns have a confirmed device completion. The
            // old leases stay reserved during stageRoots, so the install
            // cannot reuse IOVA or RAM from a not-yet-drained command.
            if(attached())for(auto &slot:returns){
                if(slot.load()!=ReturnSlot::Ready)continue;
                Drain drain{};
                drain.collect(*this,&slot,slot.dual?&slot.second:nullptr);
                const bool ok=s1.releaseMany(*this,slot.mapping,true,drain.maps,
                                             drain.extra,&a.group);
                a.finish(*this,ok,true);
                drain.finish(*this,ok,slot.dual);
                slot.store(ok?ReturnSlot::Done:ReturnSlot::Failed);
                mixed=true;
                break;
            }
#endif
            if(!mixed)a.finish(*this,s1.mapRoots(*this,a.group),false);
        }
        // Another owner could have isolated the domain after answering.
        auto result=attached()?self.result:Iova::Quarantined;
        m=result==Iova::Mapped?self.mapping:S1::Mapping{};
        if(mine)mine->store(InstallSlot::Free);
        unsigned callsNow=rootCalls,groups=rootGroups,mixed=rootPiggyback,joined=rootPeers;
        const bool report=callsNow/2048!=rootReported;
        if(report)rootReported=callsNow/2048;
        auto end=hesDeviceClock();
        IOLockUnlock(lock);
        charge(1,queued,begin);charge(2,begin,end);
#ifdef HES_S1_DIAG
        __atomic_add_fetch(calls+0,1u,__ATOMIC_RELAXED);
#endif
        if(report){
            char line[88];
            snprintf(line,sizeof line,"MARK ROOT BATCH %x %x %x %x",callsNow,groups,mixed,joined);
            hes_record(line);
        }
        return result;
    }
#endif
    bool release(const hesufs::CanoeS1::Mapping &m,bool completed,const hesufs::CanoeS1::Mapping *next
#ifdef HES_S1_PAIR_RELEASE
                 ,bool queuedToDevice
#endif
                 ){
#ifdef HES_S1_PAIR_RELEASE
        // No waiting for a partner and no handoff of stack pointers. An
        // unsubmitted request still needs the ordinary, synchronous rollback.
        const bool eligible=queuedToDevice && completed && m.index<hesufs::CanoePool::slots;
        ReturnSlot *mine=eligible && returns[m.index].offer(m,next)?&returns[m.index]:nullptr;
#ifdef HES_S1_FOUR_READS
        unsigned commands=0,leases=0;
#endif
#endif
        auto queued=hesDeviceClock();
        IOLockLock(lock);
        auto begin=hesDeviceClock();
#ifdef HES_S1_PAIR_RELEASE
        bool ok;
        if(mine && mine->load()!=ReturnSlot::Ready){
            ok=mine->load()==ReturnSlot::Done;
            countRevoke(Answered);
        }else{
            Drain drain{};
            drain.collect(*this,mine,next);
#ifdef HES_ROOT_STAGE
            Admissions incoming{};
            if(mine && attached())incoming.collect(*this);
            ok=s1.releaseMany(*this,m,completed,drain.maps,drain.extra,
                              incoming.group.count?&incoming.group:nullptr);
            incoming.finish(*this,ok,true);
#else
            ok=s1.releaseMany(*this,m,completed,drain.maps,drain.extra);
#endif
            drain.finish(*this,ok,next!=nullptr);
            if(eligible && !mine)countRevoke(Busy);
            if(!completed)countRevoke(Incomplete);
#ifdef HES_S1_FOUR_READS
            if(ok){
                commands=drain.count+1;
                leases=drain.extra+1;
            }
#endif
        }
        if(!ok)countRevoke(Errors);
        if(mine)mine->store(ReturnSlot::Free);
#else
        bool ok=s1.release(*this,m,completed,next);
#endif
        auto end=hesDeviceClock();
        IOLockUnlock(lock);
        charge(1,queued,begin);charge(3,begin,end);
#ifdef HES_S1_DIAG
        __atomic_add_fetch(calls+1,1u,__ATOMIC_RELAXED);
#endif
#ifdef HES_S1_FOUR_READS
        // Only the caller that performed a successful larger drain logs it.
        // Keep formatting and the trace queue outside the domain lock.
        if(leases>4){
            static unsigned expanded;
            const auto n=__atomic_add_fetch(&expanded,1u,__ATOMIC_RELAXED);
            if(!(n&(n-1)) || !(n&1023u)){
                char line[80];
                snprintf(line,sizeof(line),"MARK S1BATCH n=%u commands=%u leases=%u",n,commands,leases);
                hes_record(line);
            }
        }
#endif
        return ok;
    }
};
static HesUfsDomain hesUfsDomain{};
}
