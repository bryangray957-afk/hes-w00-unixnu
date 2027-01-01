// Only complete, pinned pages verified against a kernel VA are eligible.
extern "C" uintptr_t hesClientPhys(uintptr_t) __asm__("_ml_vtophys");
#ifdef HES_UFS_S1
extern "C" int hesClientVMShift __asm__("_page_shift");
extern "C" int hesClientManaged(unsigned) __asm__("_pmap_valid_page");
extern "C" unsigned hesClientCache(unsigned) __asm__("_pmap_cache_attributes");
extern "C" uintptr_t hesClientAlias(uint64_t) __asm__("_phystokv");
extern "C" uintptr_t hesClientWritable(uintptr_t) __asm__("_mmu_kvtop_wpreflight");
#endif
static unsigned hesClientStats[7]{},hesClientKinds[7]{},hesScatterPages;
#ifdef HES_UFS_S1
static unsigned hesUfsViews[7]{};
#endif
extern "C" unsigned hesReadClasses[3];
extern "C++" {
template<class Direct,class Physical>
static unsigned hesClientAddresses(IOMemoryDescriptor *b,Direct direct,uint64_t offset,unsigned pages,
                                     Physical physical,unsigned char **result,IOMemoryMap *&view){
    const unsigned bytes=pages*4096;
#ifndef HES_UFS_S1
    (void)b;
#endif
    uintptr_t va=0;
    if(direct)va=reinterpret_cast<uintptr_t>(direct->getBytesNoCopy(offset,bytes));
#ifdef HES_UFS_S1
    if(!direct){
        // Like arm64 bcopy_phys, use the existing aperture only for managed,
        // default-cache pages with a writable translation. Test the page
        // number BEFORE phystokv (which panics on addresses outside RAM).
        // No copying, mapping allocation, or address arithmetic across pages.
        // UFS and SMMU spans are always 4 KiB. XNU pmap takes logical
        // ppnums, including when four 4 KiB subpages share one VM page.
        const unsigned shift=unsigned(hesClientVMShift);
        if(shift!=12 && shift!=14)return 2;
        unsigned miss=0;
        unsigned last=~0u;
        for(unsigned i=0;i<pages;++i){
            const uint64_t pa=physical(i);
            if((pa>>shift)>~0u){miss=4;break;}
            const unsigned pn=unsigned(pa>>shift);
            if(!i || pn!=last){
                if(!hesClientManaged(pn)){miss=4;break;}
                if(hesClientCache(pn)!=2u){miss=5;break;} // VM_WIMG_DEFAULT
                last=pn;
            }
            const uintptr_t alias=hesClientAlias(pa);
            if((alias>>48)!=0xffff || (alias&4095) || hesClientWritable(alias)!=pa){
                miss=6;break;
            }
            result[i]=reinterpret_cast<unsigned char *>(alias);
        }
        if(miss){
            __atomic_add_fetch(hesUfsViews+miss,1u,__ATOMIC_RELAXED);
            // An unaligned descriptor offset is not valid for the XNU
            // non-contiguous device pager. Never round out a client range.
            // Cancel before DMA and let the existing verified reader retry.
            // Even an aligned transfer can contain a split physical page.
            // A 4 KiB scatter list cannot prove ownership of the entire 16 KiB.
            if(shift!=12)return 2;
            view=b->createMappingInTask(kernel_task,0,kIOMapAnywhere,offset,bytes);
            if(!view || view->getLength()<bytes){__atomic_add_fetch(hesClientKinds+5,1u,__ATOMIC_RELAXED);return 2;}
            va=view->getVirtualAddress();
        }
    }
#endif
    if(direct || view){
        if((va>>48)!=0xffff || (va&4095) || va>~uintptr_t(0)-bytes)return 2;
        for(unsigned i=0;i<pages;++i){
            if(hesClientPhys(va+i*4096)!=physical(i))return 3;
            result[i]=reinterpret_cast<unsigned char *>(va+i*4096);
        }
    }
    return 0;
}
}
// Every address here is a pinned, 4 KiB-aligned full page. The board
// checked the cache stride against the page size before enabling DMA.
// Transfer dirty lines before handoff. After a successful CQE and unmap,
// only invalidate stale CPU aliases. Never write them over the new data.
static void hesClientSync(unsigned char *const *addresses,unsigned pages,bool inbound=false){
    for(unsigned n=0;n<pages;++n){
        const auto address=reinterpret_cast<uintptr_t>(addresses[n]);
        for(unsigned i=0;i<4096;i+=diskIO.stride){
            auto line=address+i;
            if(inbound)__asm__ volatile("dc ivac, %0"::"r"(line):"memory");
            else __asm__ volatile("dc civac, %0"::"r"(line):"memory");
        }
    }
    __asm__ volatile("dsb sy" ::: "memory");
}
// result has one entry per page. Only entries for completed slices are
// valid and only until complete(). No returned alias is cached between I/Os.
// Zero falls back before DMA. A negative result quarantines the request.
extern "C" int hesWideClient(IOMemoryDescriptor *buffer,uint64_t offset,
                             unsigned lba,unsigned pages,unsigned char **result,IOMemoryMap **outMap){
    auto count=[](unsigned i){__atomic_add_fetch(hesClientStats+i,1u,__ATOMIC_RELAXED);};
    count(0);
    *result=nullptr;*outMap=nullptr;
    auto kind=[](unsigned i,unsigned n=1){__atomic_add_fetch(hesClientKinds+i,n,__ATOMIC_RELAXED);};
    auto *direct=OSDynamicCast(IOBufferMemoryDescriptor,buffer);
    auto *b=buffer;
    kind(direct?0:1);
    constexpr unsigned width=hesufs::CanoePool::width;
    const bool pair=pages>width;
    const unsigned slice=pair?width:pages;
    const unsigned bytes=pages*4096;
    if(!b || !pages || pages>2*width ||
       offset>b->getLength() || bytes>b->getLength()-offset){kind(2);count(1);return 0;}
    if(b->getDirection()!=kIODirectionIn){kind(3);count(1);return 0;}
#ifdef HES_UFS_S1
#ifdef HES_STAGE_SMALL
    // Use the existing staged read before pinning or installing any client PTE.
    if(pages<=4 && !pair){count(1);return 0;}
#endif
    if((!direct || pair) && (!hesGenericDMA || !hesUfsDomain.attached())){count(1);return 0;}
    if(pair && !hesufs::CanoePool::sameGroup(lba,pages))return 0;
#else
    if(!direct || pair){count(1);return 0;}
#endif
#if defined(HES_UFS_S1) && defined(HES_QUIET_BOOT)
    const auto started=hesDeviceClock();
#endif
    if(b->prepare(kIODirectionIn)!=kIOReturnSuccess){kind(4);count(1);return 0;}
    IOMemoryMap *view=nullptr;
    auto fallback=[&](unsigned i){
        *result=nullptr;
        if(view)view->release();
        count(i);b->complete(kIODirectionIn);return 0;
    };
#ifdef HES_UFS_S1
    // Active domains validate the same control state under their map lock.
    if(!hesBatchMode || (!hesUfsDomain.attached() && !hesUfsDomain.held(true)))return fallback(3);
#else
    if(!hesBatchMode || diskIO.load(hesBatchMode)!=0x0a9f00e0)return fallback(3);
#endif
    hesufs::CanoePool::Scatter sg{},second{};
    for(unsigned i=0;i<bytes;){
        IOByteCount span=0;
        uint64_t page=b->getPhysicalSegment(offset+i,&span,kIOMemoryMapperNone);
        if(span<4096)return fallback(3);
        // One descriptor query per physical run, even across two IOVAs.
        const unsigned end=i+(span>=bytes-i?bytes-i:(unsigned(span)&~4095u));
        for(;i<end;i+=4096,page+=4096){
            if(i<slice*4096){
                if(!sg.append(page,diskBase))return fallback(3);
            }else{
                for(unsigned j=0;j<sg.count;++j)if(sg.pa[j]==page)return fallback(3);
                if(!second.append(page,diskBase))return fallback(3);
            }
        }
    }
    auto physical=[&](unsigned i){return i<slice?sg.pa[i]:second.pa[i-slice];};
    if(auto error=hesClientAddresses(b,direct,offset,pages,physical,result,view))return fallback(error);
    bool fragmented=!sg.contiguous() || (pair && !second.contiguous());
    uint64_t bus=sg.pa[0];
    bool usePrds=fragmented;
    auto quarantine=[&](){
        // Keep the prepared descriptor pinned. No completion or page reuse
        // is allowed when the controller may still own either address range.
        *result=nullptr;
        if(view)view->release();
        b->retain();count(6);return -1;
    };
#ifdef HES_UFS_S1
    hesufs::CanoeS1::Mapping mapping{},next{};
    if(hesUfsDomain.attached()){
#ifdef HES_QUIET_BOOT
        hesUfsDomain.charge(0,started,hesDeviceClock());
#endif
        auto rc=hesUfsDomain.map(sg,mapping,pair?&second:nullptr,pair?&next:nullptr);
        if(rc==hesufs::CanoeIova::Unavailable)return fallback(3);
        if(rc!=hesufs::CanoeIova::Mapped)return quarantine();
        bus=mapping.lease.bus;usePrds=false;
    }else if(pair || !direct || !hesUfsDomain.held(true))return fallback(3);
#endif
    if(usePrds && !canoeIO.engine.scatterReady(sg,pages,diskBase))return fallback(3);
    hesClientSync(result,pages);
    uint64_t nextBus=0;
#ifdef HES_UFS_S1
    if(pair)nextBus=next.lease.bus;
#endif
    // Never publish only the first PRD of a mapped pair.
    unsigned id=pair && !nextBus?hesufs::CanoePool::slots:
        hesQueueRead(lba,pages,false,nullptr,bus,usePrds?&sg:nullptr,nextBus);
    bool queued=id!=hesufs::CanoePool::slots;
    bool ok=!queued || hesWaitSlot(id,true);
#ifdef HES_UFS_S1
    // One confirmed CQE covers both IOVAs. Keep both pinned on uncertainty.
    if(mapping.lease.bus && !hesUfsDomain.release(mapping,ok,next.lease.bus?&next:nullptr
#ifdef HES_S1_PAIR_RELEASE
                                                  ,queued
#endif
                                                  ))ok=false;
#endif
    if(!ok)return quarantine();
    if(!queued)return fallback(4);
    hesClientSync(result,pages,true);
    hesWideRelease(id);
#if defined(HES_DAILY_ROUTES) && defined(HES_UFS_S1)
    if(pair && pages<2*width){
        static unsigned combined;
        unsigned n=__atomic_add_fetch(&combined,1u,__ATOMIC_RELAXED);
        if(!(n&(n-1))){
            char line[72];
            snprintf(line,sizeof line,"MARK UFS TAIL n=%u pages=%u",n,pages);
            hes_record(line);
        }
    }
#endif
    *outMap=view; // Caller holds the VA through integrity verification.
#ifdef HES_UFS_S1
    if(!direct){
        kind(6,pages);
        __atomic_add_fetch(hesUfsViews+(view?1:0),pages,__ATOMIC_RELAXED);
        __atomic_add_fetch(hesUfsViews+(view?3:2),1u,__ATOMIC_RELAXED);
    }
#endif
    if(fragmented)__atomic_add_fetch(&hesScatterPages,pages,__ATOMIC_RELAXED);
    __atomic_add_fetch(hesClientStats+5,pages,__ATOMIC_RELAXED);
    return pair?2:1;
}

#ifdef HES_ROOT_STAGE
static struct {
    unsigned commands,blocks,wide;
    uint64_t wait,other;
} hesRootTotals;
#if defined(HES_READ_METER) && defined(HES_S1_DIAG) && defined(HES_STAGE_STREAM)
extern "C" uint64_t hesRootVerifyTicks;
// One extra record per rate-limited registry query. Use the same counters
// as the root completion and domain records. Times wrap in 2^32 us.
static void hesRootSnapshot(unsigned query,unsigned hz){
    auto us=[&](const uint64_t *src)->unsigned{
        uint64_t t=__atomic_load_n(src,__ATOMIC_RELAXED);
        return unsigned(t/hz*1000000+(t%hz)*1000000/hz);
    };
    char note[96];
    auto &s=hesUfsDomain;
    snprintf(note,sizeof(note),"MARK ROOT IO %x %x %x %x %x %x %x %x %x",query,
        __atomic_load_n(&hesRootTotals.commands,__ATOMIC_RELAXED),
        __atomic_load_n(&hesRootTotals.blocks,__ATOMIC_RELAXED),
        us(&hesRootTotals.wait),us(&hesRootTotals.other),us(s.cost+1),
        us(s.phaseTicks+hesufs::CanoeS1::Sync),
        us(s.phaseTicks+hesufs::CanoeS1::Validate),us(&hesRootVerifyTicks));
    hes_record(note);
}
#endif
// 1 = caller must verify before complete. 0 = no command sent. -1 =
// DMA ownership uncertain, keep the descriptor pinned. -2 = clean error.
extern "C" int hesRootClient(IOMemoryDescriptor *b,uint64_t offset,unsigned lba,unsigned pages,
                             hesufs::RootRead::Scratch *work,IOMemoryMap **outMap){
    using R=hesufs::RootRead;
    using Pool=hesufs::CanoePool;
    if(!hesGenericDMA || !hesWideLimit() || !hesBatchMode || !diskIO.stride ||
       !b || !work || !outMap || !hesUfsDomain.attached() || !R::allowed(lba,pages) ||
       (offset&4095) || offset>b->getLength() || pages*4096>b->getLength()-offset ||
       b->getDirection()!=kIODirectionIn)return 0;
    *outMap=nullptr;
    auto *direct=OSDynamicCast(IOBufferMemoryDescriptor,b);
    __atomic_add_fetch(hesClientStats,1u,__ATOMIC_RELAXED);
    __atomic_add_fetch(hesClientKinds+(direct?0:1),1u,__ATOMIC_RELAXED);
    const auto begin=hesDeviceClock();
    if(b->prepare(kIODirectionIn)!=kIOReturnSuccess){
        __atomic_add_fetch(hesClientKinds+4,1u,__ATOMIC_RELAXED);
        return 0;
    }
    IOMemoryMap *view=nullptr;
    auto cancel=[&](unsigned cause,bool failed=false){
        if(view)view->release();
        __atomic_add_fetch(hesClientStats+cause,1u,__ATOMIC_RELAXED);
        return b->complete(kIODirectionIn)==kIOReturnSuccess && !failed?0:-2;
    };
    auto quarantine=[&](){
        if(view)view->release();
        b->retain();
        __atomic_add_fetch(hesClientStats+6,1u,__ATOMIC_RELAXED);
        return -1;
    };
    bool fragmented=false;
    for(unsigned i=0;i<pages;){
        IOByteCount bytes=0;
        auto pa=b->getPhysicalSegment(offset+4096*i,&bytes,kIOMemoryMapperNone);
        if(bytes<4096 || !Pool::validClient(pa,1,diskBase))return cancel(3);
        if(i && pa!=work->pa[i-1]+4096)fragmented=true;
        unsigned n=bytes>=4096*(pages-i)?pages-i:unsigned(bytes>>12);
        if(pa>(1ull<<36)-4096*n || (pa<diskBase && pa+4096*n>diskBase))return cancel(3);
        for(unsigned j=0;j<n;j++)work->pa[i++]=pa+4096*j;
    }
    auto physical=[&](unsigned i){return work->pa[i];};
    if(auto error=hesClientAddresses(b,direct,offset,pages,physical,work->va,view))return cancel(error);
    hesUfsDomain.charge(0,begin,hesDeviceClock());
    hesufs::CanoeS1::Mapping map{};
    auto rc=hesUfsDomain.mapRoot(work->pa,pages,work->index,map);
    if(rc==hesufs::CanoeIova::Unavailable)return cancel(3);
    if(rc!=hesufs::CanoeIova::Mapped)return quarantine();
    // Only the managed, normal-cache, write-checked RAM aperture was
    // qualified. Preserve both line walks on all other alias types.
    const bool eligible=!direct && !view;
    const unsigned state=hesRootSnoop.mode();
    const bool coherent=eligible && state==hesufs::RootSnoop::Coherent;
    work->policy=coherent?R::Scratch::Fast:
        eligible && state==hesufs::RootSnoop::Cold?R::Scratch::Test:R::Scratch::Explicit;
    if(coherent)hesRootFence();
    else hesClientSync(work->va,pages);
    bool failed=false;
    auto submit=hesDeviceClock();
    unsigned id=hesEnqueueRoot(lba,pages,map.lease.bus,failed);
    bool queued=id<Pool::slots;
    bool ok=!queued || hesWaitSlot(id,true);
    auto ready=hesDeviceClock();
    if(!hesUfsDomain.release(map,ok,nullptr
#ifdef HES_S1_PAIR_RELEASE
                             ,queued
#endif
                             ) || !ok)return quarantine();
    if(!queued)return cancel(4,failed);
    if(coherent)hesRootFence();
    else if(eligible)hesRootReadback(work->va,pages);
    else hesClientSync(work->va,pages,true);
    hesWideRelease(id);
    // Hex keeps all five full-width counters inside a 96-byte event.
    // Both timers measure elapsed ticks; concurrent readers overlap.
    auto &commands=hesRootTotals.commands,&blocks=hesRootTotals.blocks,&wide=hesRootTotals.wide;
    auto &wait=hesRootTotals.wait,&other=hesRootTotals.other;
    __atomic_add_fetch(&wait,ready-submit,__ATOMIC_RELAXED);
    __atomic_add_fetch(&other,(submit-begin)+(hesDeviceClock()-ready),__ATOMIC_RELAXED);
    __atomic_add_fetch(&blocks,pages,__ATOMIC_RELAXED);
    if(pages>2*Pool::width)__atomic_add_fetch(&wide,1u,__ATOMIC_RELAXED);
    const unsigned n=__atomic_add_fetch(&commands,1u,__ATOMIC_RELAXED);
    if(!(n&(n-1)) || !(n&2047u)){
        char line[96];
        snprintf(line,sizeof line,"MARK ROOT DMA %x %x %x %llx %llx",n,
            __atomic_load_n(&blocks,__ATOMIC_RELAXED),__atomic_load_n(&wide,__ATOMIC_RELAXED),
            __atomic_load_n(&wait,__ATOMIC_RELAXED),__atomic_load_n(&other,__ATOMIC_RELAXED));
        hes_record(line);
    }
    *outMap=view;
    if(!direct){
        __atomic_add_fetch(hesClientKinds+6,pages,__ATOMIC_RELAXED);
        __atomic_add_fetch(hesUfsViews+(view?1:0),pages,__ATOMIC_RELAXED);
        __atomic_add_fetch(hesUfsViews+(view?3:2),1u,__ATOMIC_RELAXED);
    }
    if(fragmented)__atomic_add_fetch(&hesScatterPages,pages,__ATOMIC_RELAXED);
    __atomic_add_fetch(hesClientStats+5,pages,__ATOMIC_RELAXED);
    return 1;
}
#endif
