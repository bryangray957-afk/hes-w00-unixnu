#pragma once
#include "canoe_iova.h"
#include "canoe_its.h"
#include "tlb.h"
#ifdef HES_UFS_DATA
#include "canoe_data_map.h"
#elif defined(HES_ROOT_STAGE)
#include "canoe_root.h"
#include "canoe_fixed_map.h"
#endif
namespace hesufs {
// Dedicated address space on the bank already routed solely to SID 0x60.
// Keep SMR/S2CR, GR1, USB's CB3 and global invalidation registers untouched.
struct CanoeS1 {
    static constexpr uint64_t extra=0x110000000ull,client=extra+Aperture::length();
    // One permanent Device-nGnRE page at the end of this L3, outside the
    // normal-memory extent. The ITS translator is 64 bytes into the page.
    static constexpr uint64_t msiPage=extra+2047*4096;
    static constexpr uint64_t msiBus=msiPage+(CanoeIts::translator&4095);
    static constexpr uint64_t msiEntry=uint64_t(CanoeIts::translator&~4095u)|(3ull<<53)|0xe4b;
    static_assert(client+CanoeIova::wideBytes<=msiPage,"MSI overlaps client IOVAs");
    static constexpr unsigned original=0x0a9f00e0,request=0x1027;
    static constexpr unsigned baseTables=9;
#ifdef HES_UFS_DATA
    static constexpr unsigned tableCount=hesstore::DataMap::total;
    static_assert(hesstore::DataMap::leaf==baseTables && msiPage+4096==hesstore::DataCommand::bus);
#elif defined(HES_ROOT_STAGE)
    static constexpr unsigned tableCount=FixedMap<RootRead>::total;
    static_assert(FixedMap<RootRead>::leaf==baseTables && msiPage+4096==RootRead::bus);
#else
    static constexpr unsigned tableCount=baseTables;
#endif
    enum Phase:unsigned { Off, Prepared, Switching, Live, Restored, Isolated };
    unsigned stats[7]{},ctl=0,pool=0;
    // This is a bound on one group of completed reads, independent of MCQ
    // depth. A command can own two separate 28-page PRDs.
    static constexpr unsigned maxCommands=4;
#ifdef HES_S1_FOUR_READS
    static constexpr unsigned maxJoined=2*maxCommands;
    static_assert(maxJoined*CanoePool::width<=512,"stay within leaf invalidate budget");
#else
    static constexpr unsigned maxJoined=maxCommands;
#endif
    uint64_t tableBase=0,used=0;
    volatile uint64_t *msiLeaf=nullptr;
    Tables tables{};
    CanoeIova clients{};
    struct Mapping {
        CanoeIova::Lease lease{};
        unsigned index=CanoePool::slots;
    };
    unsigned phase()const{return __atomic_load_n(stats,__ATOMIC_ACQUIRE);}
    void stage(Phase p){__atomic_store_n(stats,unsigned(p),__ATOMIC_RELEASE);}
    void reason(unsigned v){__atomic_store_n(stats+1,v,__ATOMIC_RELAXED);}
    bool isolate(unsigned why){
        reason(why);stage(Isolated);return false;
    }
    bool prepare(volatile uint64_t *va,uint64_t pa,unsigned base,uint64_t extension,unsigned bytes){
        if(phase()!=Off || !va || !pa || ((uintptr_t(va)|pa|extension|bytes)&4095) ||
           (base&(CanoePool::bytes-1)) || base<0xbd220000 || base>0xc0000000-CanoePool::bytes ||
           pa>(1ull<<36)-tableCount*4096 || bytes>Aperture::length() ||
           (bytes && (!extension || extension>(1ull<<36)-bytes)))return false;
        auto overlaps=[](uint64_t a,unsigned n,uint64_t b,unsigned m){
            return n && m && a<b+m && b<a+n;
        };
        if(overlaps(pa,tableCount*4096,base,CanoePool::bytes) ||
           overlaps(pa,tableCount*4096,extension,bytes) ||
           overlaps(base,CanoePool::bytes,extension,bytes))return false;
        for(unsigned j=0;j<tableCount*512;j++)if(va[j])return false;
        Tables::Page pages[4];
        for(unsigned i=0;i<4;i++)pages[i]={va+512*i,pa+4096*i};
        Tables::Page leaves[3];
        for(unsigned i=0;i<3;i++)leaves[i]={va+512*(6+i),pa+4096*(6+i)};
        if(!tables.build(pages,4,40,36,extra) || !tables.addClientLeaves(leaves) ||
           !clients.attach(tables,client,CanoeIova::wideBytes,(1ull<<36)-1))return false;
        // 4 GiB+ window shares L0 with the identity pool but uses a
        // different L1 entry. No mapping for the firmware exit record.
        va[512+(base>>30)]=(pa+4*4096)|3;
        va[4*512+((base>>21)&511)]=(pa+5*4096)|3;
        for(unsigned i=0;i<CanoePool::bytes/4096;i++){
            if(i==15)continue;
            unsigned addr=base+i*4096;
            va[5*512+((addr>>12)&511)]=uint64_t(addr)|(3ull<<53)|0xf47;
        }
        for(unsigned i=0;i<bytes;i+=4096)
            if(!tables.mapCoherentRW(extra+i,extension+i))return false;
        msiLeaf=va+baseTables*512-1;
        pool=base;tableBase=pa;stage(Prepared);return true;
    }
    enum Check { Full, BeforeInstall, Owned };
    template<class IO> bool current(IO &io, Check check=Full){
        if(phase()!=Live)return false;
        uint32_t control=0,tcr=0,fsr=0;
        uint64_t ttbr0=0;
        const bool tables=check!=BeforeInstall;
        io.readContextState(control,fsr,tables?&tcr:nullptr,tables?&ttbr0:nullptr);
        bool ok=(fsr&~0x600u)==0 && control==ctl &&
                (!tables || (ttbr0==tableBase && tcr==0x803518));
        if(ok && check==Full){
            uint32_t first=0,at800=0;
            io.readGr1Pair(first,at800);
            ok=first==0x1f000 && at800==1;
        }
        if(!ok){
            __atomic_store_n(stats+6,fsr,__ATOMIC_RELAXED);
            return isolate(14);
        }
        return true;
    }
    // Once, with diskLock held, MCQ idle, before publishing any client.
    // Only reached after both ITS test events have reached their target CPUs.
    template<class IO> bool installMsi(IO &io){
        if(!current(io) || used || !msiLeaf || *msiLeaf ||
           io.contextRead(0x38)!=0xf404ff44)return false;
        *msiLeaf=msiEntry;
        if(!io.publishTables(tableBase) || !syncAsid(io,0) || !current(io) ||
           *msiLeaf!=msiEntry)return isolate(17);
        return true;
    }
    // Caller holds diskLock, legacy and task queues stopped, MCQ not enabled.
    // An unchanged precondition failure may continue with the previous path.
    template<class IO> bool activate(IO &io){
        if(phase()!=Prepared)return phase()==Off;
        if(!io.quiet() || !io.contextOwned(0))return isolate(4);
        if(io.readGr1(0)!=0x1f000 || io.readGr1(0x800)!=1 || io.contextRead(0)!=original ||
           io.contextRead(0x30) || io.contextRead(0x10)!=0x60 ||
           io.faultStatus()!=0x400 || io.contextRead(0x7f4)){
            reason(5);stage(Off);return true;
        }
        uint64_t old0=io.readContext64(0x20),old1=io.readContext64(0x28);
        unsigned ma=io.contextRead(0x38),mb=io.contextRead(0x3c);
        if(old0==~0ull || old1==~0ull || !io.publishTables(tableBase) ||
           !io.quiet() || !io.contextOwned(0))return isolate(6);
        stage(Switching);
        io.contextWrite(0x10,0x38011);io.contextWrite(0x30,0x803518);
        io.writeContext64(0x20,tableBase);io.writeContext64(0x28,0);
        io.contextWrite(0x38,0xf404ff44);io.contextWrite(0x3c,0);
        auto configured=[&](){
            unsigned v=io.contextRead(0x10);
            return (v==0x38011 || v==0x38071) && io.contextRead(0x30)==0x803518 &&
                io.readContext64(0x20)==tableBase && !io.readContext64(0x28) &&
                io.contextRead(0x38)==0xf404ff44 && !io.contextRead(0x3c);
        };
        if(configured()){
            if(!syncAsid(io,0) || !io.quiet())return isolate(7);
            io.contextWrite(0,request);
            ctl=io.contextRead(0);
            __atomic_store_n(stats+2,ctl,__ATOMIC_RELAXED);
            if((ctl&0x1fff)==request || (ctl&0x1fff)==0x1021 ||
               (ctl&0x1fff)==0x27 || (ctl&0x1fff)==0x21){
                if(!configured() || !io.quiet() || !io.contextOwned(0))return isolate(8);
                stage(Live);return current(io);
            }
        }
        // No translated command has been sent. Restore only a stopped HCI.
        if(!io.quiet() || !io.contextOwned(0))return isolate(9);
        io.contextWrite(0,original);
        if(io.contextRead(0)!=original || !syncAsid(io,0))return isolate(10);
        io.contextWrite(0x10,0x60);io.contextWrite(0x30,0);
        io.writeContext64(0x20,old0);io.writeContext64(0x28,old1);
        io.contextWrite(0x38,ma);io.contextWrite(0x3c,mb);
        if(io.contextRead(0x10)!=0x60 || io.contextRead(0x30) ||
           io.readContext64(0x20)!=old0 || io.readContext64(0x28)!=old1 ||
           io.contextRead(0x38)!=ma || io.contextRead(0x3c)!=mb ||
           io.faultStatus()!=0x400 || !io.quiet() || !io.contextOwned(0))return isolate(11);
        reason(12);stage(Restored);return true;
    }
    // Keep the four measured stages disjoint. ASID synchronization includes
    // its own ownership reads. All other context checks count as validation.
    enum Part { TablesWork, Publish, Sync, Validate };
    template<class IO,class Fn> static inline bool measure(IO &io,Part part,Fn fn){
#ifdef HES_S1_DIAG
        auto start=io.diagClock();
        bool ok=fn();
        io.diagCharge(part,start,io.diagClock());
        return ok;
#else
        (void)io;(void)part;
        return fn();
#endif
    }
    template<class IO> struct Ops {
        CanoeS1 &d; IO &io;
        bool defer=false;
        unsigned pendingCount=0;
        // The last range joins the deferred ones in place. Avoid a second
        // array on the kernel stack while all leases are still reserved.
        TlbRange pending[CanoeS1::maxJoined]{};
#ifdef HES_ROOT_STAGE
        bool stagingRoots=false;
#endif
        bool mapClientPages(uint64_t bus,const CanoePool::Scatter &s){
            for(unsigned i=0;i<s.count;i++){
                auto pa=s.pa[i];
                if(!CanoePool::validClient(pa,1,d.pool) ||
                    (pa>=d.tableBase && pa<d.tableBase+tableCount*4096))return false;
            }
            return measure(io,TablesWork,[&]{return d.tables.mapCoherentPages(bus,s.pa,s.count);});
        }
#ifdef HES_ROOT_STAGE
        bool mapRootPages(uint64_t bus,const uint64_t *pa,unsigned count,uint16_t *index){
            for(unsigned i=0;i<count;++i){
                if(!CanoePool::validClient(pa[i],1,d.pool) ||
                   (pa[i]>=d.tableBase && pa[i]<d.tableBase+tableCount*4096))return false;
            }
            return measure(io,TablesWork,[&]{return d.tables.mapCoherentPages(bus,pa,count,index);});
        }
#endif
        bool update(uint64_t bus,size_t n,bool remove){
#ifdef HES_S1_DIAG
            auto start=io.diagClock();
            bool reached=false;
#endif
            bool ok=d.tables.update(bus,n,remove,[&](uint64_t a,size_t len){
#ifdef HES_S1_DIAG
                // Stop the table timer before the callback publishes anything.
                reached=true;
                io.diagCharge(TablesWork,start,io.diagClock());
#endif
#ifdef HES_ROOT_STAGE
                // The lock owner publishes all staged installs together.
                // Never add a fresh install to the revoke range list.
                if(!remove && stagingRoots)return true;
#endif
                // A paired mapping or removal has one publication. Never
                // recycle an IOVA before a completed invalidate on removal.
                if(defer){
                    if(pendingCount>=CanoeS1::maxJoined-1)return false;
                    pending[pendingCount++]={a,len};
                    return true;
                }
                if(!measure(io,Publish,[&]{return io.publishTables(d.tableBase);}))return false;
                bool ready;
                if(remove){
                    // One leaf-range invalidate covers every slice of a joined
                    // removal (earlier slices deferred their sync above).
                    pending[pendingCount]={a,len};
                    ready=measure(io,Sync,[&]{
#ifdef HES_ROOT_STAGE
                        // Dedicated UFS CB0/ASID 0. Keep small reads local.
                        // Cap a 1 MiB revoke at one invalidate instead of 256.
                        return syncAsidPages(io,0,pending,pendingCount+1,16);
#else
                        return syncAsidPages(io,0,pending,pendingCount+1);
#endif
                    });
                    pendingCount=0;
                }else ready=measure(io,Validate,[&]{return io.contextOwned(0);});
                return ready && measure(io,Validate,[&]{return d.current(io,Owned);});
            });
#ifdef HES_S1_DIAG
            if(!reached)io.diagCharge(TablesWork,start,io.diagClock());
#endif
            return ok;
        }
        bool commit(uint64_t bus,size_t n){return update(bus,n,false);}
        bool unmapAndDrain(uint64_t bus,size_t n){return update(bus,n,true);}
    };
    // Caller serializes leaf changes, never holds this lock waiting for I/O.
    // Two slices of the same wired request share one publication and
    // one tag. Neither lease escapes the caller's domain lock until both PTE
    // ranges have been published and their context has been verified.
    template<class IO> CanoeIova::Result map(IO &io,const CanoePool::Scatter &sg,Mapping &m,
                        const CanoePool::Scatter *second=nullptr,Mapping *next=nullptr){
        if((second==nullptr)!=(next==nullptr) || &m==next)return CanoeIova::Unavailable;
        if(!measure(io,Validate,[&]{return current(io,BeforeInstall);}))return CanoeIova::Quarantined;
        static_assert(CanoePool::slots==64,"one bit per client lease");
        const uint64_t spare=~used;
        if(!spare || (second && !(spare & (spare-1))))return CanoeIova::Unavailable;
        unsigned i=__builtin_ctzll(spare);
        Ops<IO> ops{*this,io,second!=nullptr};
        auto result=clients.map(ops,i,sg,m.lease);
        if(result==CanoeIova::Mapped){
            m.index=i;used|=1ull<<i;
            if(second){
                ops.defer=false;
                unsigned j=__builtin_ctzll(~used);
                result=clients.map(ops,j,*second,next->lease);
                if(result==CanoeIova::Unavailable){
                    // Even an unsubmitted translation must drain before reuse.
                    if(!clients.release(ops,i,m.lease,true)){
                        isolate(16);return CanoeIova::Quarantined;
                    }
                    used&=~(1ull<<i);m={};return result;
                }
                if(result!=CanoeIova::Mapped){
                    isolate(15);return CanoeIova::Quarantined;
                }
                next->index=j;used|=1ull<<j;
            }
            __atomic_add_fetch(stats+3,sg.count+(second?second->count:0),__ATOMIC_RELAXED);
        }else if(result==CanoeIova::Quarantined)isolate(15);
        return result;
    }
#ifdef HES_ROOT_STAGE
    // Scratch belongs to a wired, synchronous request. Only the lock
    // owner touches it from admission to the final context readback.
    struct RootInstall {
        const uint64_t *pa=nullptr;
        unsigned n=0;
        uint16_t *index=nullptr;
        Mapping mapping{};
        CanoeIova::Result result=CanoeIova::Unavailable;
    };
    struct RootGroup {
        RootInstall *item[maxCommands]{};
        unsigned count=0,installed=0;
    };
    template<class IO> bool stageRoots(Ops<IO> &ops,RootGroup &g){
        static_assert(RootRead::clientBase==client && RootRead::slots==CanoePool::slots &&
                      RootRead::unit==CanoePool::width && client+CanoeIova::wideBytes<=msiPage);
        if(!g.count || g.count>maxCommands || g.installed)return false;
        ops.stagingRoots=true;
        for(unsigned k=0;k<g.count;k++){
            if(!g.item[k])return false;
            auto &in=*g.item[k];
            in.result=CanoeIova::Unavailable;
            in.mapping={};
            if(!in.pa || !in.n || in.n>RootRead::maxPages || !in.index)continue;
            const unsigned run=RootRead::units(in.n);
            const uint64_t free=~used;
            uint64_t heads=free;
            for(unsigned i=1;i<run;i++)heads&=free>>i;
            if(!heads)continue;
            unsigned tag=__builtin_ctzll(heads);
            in.result=clients.mapRoot(ops,tag,in.pa,in.n,in.index,in.mapping.lease);
            if(in.result==CanoeIova::Quarantined)return false;
            if(in.result!=CanoeIova::Mapped)continue;
            in.mapping.index=tag;
            used|=((1ull<<run)-1)<<tag;
            ++g.installed;
            __atomic_add_fetch(stats+3,in.n,__ATOMIC_RELAXED);
        }
        ops.stagingRoots=false;
        return true;
    }
    // One guard, one publication and one owner/readback check. No request
    // may use its mapping before true is returned. On failure the entire
    // domain is isolated and the caller quarantines all offered requests.
    template<class IO> bool mapRoots(IO &io,RootGroup &g){
        Ops<IO> ops{*this,io};
        if(!measure(io,Validate,[&]{return current(io,BeforeInstall);}))return false;
        if(!stageRoots(ops,g))return isolate(15);
        if(!g.installed)return true;
        if(!measure(io,Publish,[&]{return io.publishTables(tableBase);}) ||
           !measure(io,Validate,[&]{return io.contextOwned(0);}) ||
           !measure(io,Validate,[&]{return current(io,Owned);}))return isolate(15);
        return true;
    }
    template<class IO> CanoeIova::Result mapRoot(IO &io,const uint64_t *pa,unsigned n,
                                                uint16_t *index,Mapping &m){
        RootInstall request{pa,n,index};
        RootGroup g{{&request},1};
        bool ok=mapRoots(io,g);
        m=ok?request.mapping:Mapping{};
        return ok?request.result:CanoeIova::Quarantined;
    }
#endif
    template<class IO> bool releaseMany(IO &io,const Mapping &m,bool completed,
                                       const Mapping *const *peers,unsigned count
#ifdef HES_ROOT_STAGE
                                       ,RootGroup *incoming=nullptr
#endif
                                       ){
        // One invalidate covers all ranges. If a command did not complete,
        // keep every lease pinned. Never return a partial group.
        if((!peers && count) || count > CanoeS1::maxJoined-1)return isolate(16);
        Ops<IO> ops{*this,io,count!=0};
        uint64_t retired=0;
        if(!completed || !measure(io,Validate,[&]{return current(io);}))return isolate(16);
#ifdef HES_ROOT_STAGE
        // Reserve fresh, disjoint IOVAs while every old owner is still
        // live. The final removal publishes both sets, validates ownership,
        // drains revoked addresses and checks the domain before any reply.
        if(incoming && !stageRoots(ops,*incoming))return isolate(16);
#endif
        if(!clients.release(ops,m.index,m.lease,completed,&retired))return isolate(16);
        for(unsigned i=0;i<count;i++){
            ops.defer=(i + 1u < count);
            const Mapping &peer=*peers[i];
            if(!clients.release(ops,peer.index,peer.lease,true,&retired))return isolate(16);
        }
        // Keep the entire group reserved if any later slice fails.
        used&=~retired;
        __atomic_add_fetch(stats+4,count+1u,__ATOMIC_RELAXED);
        return true;
    }
    template<class IO> bool release(IO &io,const Mapping &m,bool completed,const Mapping *next=nullptr){
        const Mapping *one=next;
        return releaseMany(io,m,completed,next?&one:nullptr,next?1u:0u);
    }
};
}
