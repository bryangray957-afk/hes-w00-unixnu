// Only the serialized primary display loop touches these slots. A producer
// can request evacuation, but cannot change a mapping or a display register.
namespace {
struct GuardCounters {
    unsigned seen,accepted,latched,evicted,reused,failed[10],warm,last;
    unsigned privateFlip,returns,resumed,bgra;
    bool recovering;
    void returned(unsigned flip){
        privateFlip=flip;
        recovering=true;
        warm=0;
        ++returns;
        if(returns<=4 || !(returns&(returns-1)))log3("PRIVATE",flip,latched,returns);
    }
    void confirmed(){
        ++latched;
        if(!wide && (++bgra<=2 || !(bgra&(bgra-1)))){
            char line[72];
            snprintf(line,sizeof line,"MARK DPU METAL8 %x %x %x",flips,bgra,latched);
            hes_record(line);
        }
        if(resumed!=returns){
            resumed=returns;
            if(resumed<=4 || !(resumed&(resumed-1)))log3("REJOIN",flips,latched,resumed);
        }
    }
    void note(unsigned reason){
        if(reason!=9)warm=0;
        ++seen;
        if(!reason)++accepted;
        else if(reason<10)++failed[reason];
        const auto ms=unsigned(displayNowNs()/1000000);
        // Cumulative rejection counters need fewer reports than frame timing.
        if(seen>4 && (seen&(seen-1)) && unsigned(ms-last)<16000)return;
        last=ms;
        char line[96];
        int n=snprintf(line,sizeof line,"MARK DPU PASS %x %x %x %x %x %x",ms,seen,accepted,latched,evicted,reused);
        if(n>0 && unsigned(n)<sizeof line)hes_record(line);
        n=snprintf(line,sizeof line,"MARK DPU MISS %x %x %x %x %x %x %x %x %x %x",ms,
                  failed[1],failed[2],failed[3],failed[4],failed[5],failed[6],failed[7],failed[8],failed[9]);
        if(n>0 && unsigned(n)<sizeof line)hes_record(line);
    }
} guardCounters;
}
#ifdef HES_GPU_PRESENT
// GPU destinations 0,1,2 map to DPU slots 0,1,5. Never lend the extra
// destination to a surface, including while a direct writer is blocked.
static constexpr unsigned privateDpuSlot(unsigned out){return out<2?out:kBorrowEnd;}
static bool extraUnavailable;
// A completed pair may contain a mixture of borrowed and A2D images.
// Retain both pins, and every producer lease, until the next verified
// hardware edge. No CPU/boot image or format transition can enter here.
static bool rotationPair(bool half,unsigned &leases){
    leases=0;
    if(flips<64 || !overlap.held || !overlap.verified || edge.disabled || wide!=half ||
       front==overlap.held || frame()!=overlap.after)return false;
    unsigned occupied=0;
    for(unsigned n=0;n<kSlots;++n){
        const auto &slot=slots[n];
        if(front!=addr(n) && overlap.held!=addr(n)){
            if(slot.leased)return false;
            continue;
        }
        if(!slot.prepared || !slot.memory || slot.cpu)return false;
        if(n>=2 && n<kBorrowEnd){
            if(!slot.leased || !slot.surface || slot.half!=half ||
               slot.lease>=3 || (leases&(1u<<slot.lease)))return false;
            leases|=1u<<slot.lease;
        }else if(slot.leased || slot.surface || !slot.half)return false;
        ++occupied;
    }
    return occupied==2 && (leases || !extraUnavailable);
}
#endif
extern "C" bool hes_dpu_borrow(OSObject *surface,IOMemoryDescriptor *memory,void *timer,unsigned *id){
    auto &stats=guardCounters;
    // The presenter has already checked the exact native dimensions, format
    // and pitch. Match the complete allocation again before choosing a PTE count.
    const auto bytes=memory?memory->getLength():0;
    const bool half=bytes==HalfBytes;
    if(!gDpu.live || queued.next || monitor || !timer ||
       !surface || !memory || !id || (half ? !allowHalf : (bytes!=Bytes || wide)) ||
       !overlap.verified || pipeMask!=3 || flips<64){
        stats.note(8);
        return false;
    }
    // Use the existing eight-flip format stability window on the private
    // path. Only confirmed flips advance it. No new timer or synthetic vblank.
    if(half && stats.recovering){
        if(unsigned(flips-stats.privateFlip)<8){stats.note(8);return false;}
        stats.recovering=false;
    }
    // A negative hint can only skip a direct attempt. The private copy
    // independently checks the producer and the destination before use.
    const bool cpuPair=!wide && ((front==addr(0) && overlap.held==addr(1)) ||
                                (front==addr(1) && overlap.held==addr(0)));
#ifdef HES_GPU_PRESENT
    unsigned protectedLeases=0;
    const bool rotate=rotationPair(half,protectedLeases);
    if((cpuPair || (rotate && !protectedLeases)) && hes_scanout_no_writer()){
        stats.note(1);return false;
    }
#else
    if(cpuPair && hes_scanout_no_writer()){
        stats.note(1);return false;
    }
    // On a third, distinct surface the old lease can remain in place
    // through programming. The next paired edge or full confirmation
    // retires it. A writer still has to pass the complete page-set check.
    const bool rotate=overlap.held && !edge.disabled && wide==half &&
        front>=addr(2) && front<addr(kBorrowEnd) &&
        overlap.held>=addr(2) && overlap.held<addr(kBorrowEnd) &&
        front!=overlap.held && frame()==overlap.after;
#endif
    if((!rotate && !releasePrevious()) || !readyToFlip()){stats.note(8);return false;}
    // Mapping lifetime and GPU exclusion have different bounds. A cached
    // descriptor only avoids prepare + page walk + TLBI. Even an exact
    // cache hit must match the current producer proof and every PTE.
    unsigned i=kSlots,live=0;
    for(unsigned k=2;k<kBorrowEnd;++k){
        const auto &v=slots[k];
        if(v.leased)live|=1u<<v.lease;
        if(v.leased || front==addr(k) || overlap.held==addr(k)){
            if(v.memory==memory){stats.note(6);return false;}
            continue;
        }
        if(v.memory==memory){i=k;continue;}
        if(i==kSlots || (slots[i].memory!=memory && slots[i].memory &&
            (!v.memory || unsigned(flips-v.lastUsed)>unsigned(flips-slots[i].lastUsed))))i=k;
    }
#ifdef HES_GPU_PRESENT
    const bool unsafe=rotate && live!=protectedLeases;
#else
    const bool unsafe=rotate && live!=3u && live!=5u && live!=6u;
#endif
    if(i==kSlots || live>=7u || unsafe){
        stats.note(6);return false;
    }
    const unsigned lease=__builtin_ctz(~live & 7u);
    Slot &s=slots[i];
    if(s.memory==memory && s.surface==surface && s.prepared && s.half==half){
        ++stats.reused;
    }else{
        if(s.memory && !unbind(i)){stats.note(8);return false;}
        memory->retain();surface->retain();
        s.memory=memory;s.surface=surface;s.half=half;
        if(!bind(i)){
            unbind(i);
            stats.note(8);return false;
        }
    }
    const auto *ptes=ptTable(3+i*(kSlotBytes>>21));
    const unsigned rc=hes_scanout_claim(lease,ptes,half?HalfPages:Pages,timer,id);
    if(rc){
        stats.note(rc);return false;
    }
    s.lease=lease;
    s.lastUsed=flips;
    s.leased=true;
    // Require a short run of verified frames before changing both VIGs.
    if(half && !wide && stats.warm<2){
        ++stats.warm;
        releaseUnscanned();
        stats.note(9);return false;
    }
    if(!readyToFlip()){
        releaseUnscanned();
        stats.note(8);return false;
    }
    queued.protectedSlot=overlap.held;
    queued.begin(addr(i),half);
    // Format transitions always take the full post-flush confirmation.
    if(wide==half)overlap.arm();
    else overlap.armed=false;
    stats.note(0);
    return true;
}
extern "C" void hes_dpu_borrowed_latched(){guardCounters.confirmed();}
extern "C" IOMemoryDescriptor *hes_dpu_evict(bool *defer){
    // A conflict on the previous front needs only the outstanding edge.
    if(defer)*defer=false;
    if(queued.next || !gDpu.live)return nullptr;
#ifdef HES_GPU_PRESENT
    if(defer && wide && !monitor && pipeMask==3 && overlap.held){
        // On a verified pair the third slot can make progress while the
        // writer waits. A callback may also outlive the original pair.
        unsigned leases=0;
        if(rotationPair(true,leases)){
            bool previous=false,current=false;
            for(unsigned k=2;k<kBorrowEnd;++k){
                if(!slots[k].leased || !hes_scanout_requested(slots[k].lease))continue;
                previous|=addr(k)==overlap.held;
                current|=addr(k)==front;
            }
            if(!current){
                static unsigned yields;
                if(previous && ++yields==1)hes_record("MARK DPU PREVIOUS pending");
                *defer=previous;
                return nullptr;
            }
        }
    }
#endif
    if(!releasePrevious())return nullptr;
    const unsigned i=hes_dpu_front();
    if(i<2 || i>=kBorrowEnd || !slots[i].leased || !hes_scanout_requested(slots[i].lease))return nullptr;
    ++guardCounters.evicted;
    return slots[i].memory;
}

#ifdef HES_GPU_PRESENT
extern "C" bool hes_gpu_copy(IOMemoryDescriptor *,bool,unsigned,IOMemoryDescriptor **,bool *);
// The caller holds either a validated swap or the lease on the current front.
// No CPU view of either image is needed. When both private buffers are
// occupied, use a third one only while waiting for the previous extra edge.
extern "C" bool hes_dpu_gpu_copy(IOMemoryDescriptor *source,bool half,bool evacuate,bool *retry=nullptr){
    if(retry)*retry=false;
    if(!source || monitor || !gDpu.live || queued.next || pipeMask!=3 ||
       (half && !allowHalf) || source->getLength()!=(half?HalfBytes:Bytes))return false;
    unsigned protectedLeases=0;
    const bool rotate=!evacuate && rotationPair(half,protectedLeases);
    if((!rotate && !releasePrevious()) || !readyToFlip())return false;
    unsigned out=0;
    while(out<3 && (front==addr(privateDpuSlot(out)) ||
                    overlap.held==addr(privateDpuSlot(out))))++out;
    if(out>=3 || (out==2 && !rotate))return false;
    const unsigned n=privateDpuSlot(out);
    auto &slot=slots[n];
    if(slot.cpu || slot.leased || overlap.held==addr(n) || front==addr(n))return false;
    if(evacuate){
        const unsigned i=hes_dpu_front();
        if(i<2 || i>=kBorrowEnd || !slots[i].leased || slots[i].memory!=source ||
           slots[i].half!=half || !hes_scanout_requested(slots[i].lease))return false;
    }
    IOMemoryDescriptor *target=nullptr;
    bool pending=false;
    if(!hes_gpu_copy(source,half,out,&target,&pending) || !target || target==source ||
       target->getLength()<HalfBytes || !readyToFlip()){
        // The validated head is retried by the normal timer. A failed
        // first allocation must never make a third buffer mandatory.
        if(pending){
            if(retry)*retry=true;
        }else if(out==2 && !slot.memory)extraUnavailable=true;
        return false;
    }
    if(!slot.memory){
        target->retain();
        slot.memory=target;
        slot.half=true; // Always pin the whole private allocation, including on BGRA.
        if(!bind(n)){
            if(out==2)extraUnavailable=true;
            unbind(n);
            return false;
        }
    }
    if(slot.memory!=target || !slot.prepared || !readyToFlip())return false;
    // A blocked writer may resume only after full confirmation. It cannot
    // rely on early retirement via overlap. A normal swap uses the timer.
    if(evacuate)return switchTo(addr(n),half);
    // A slow blit may already have covered the hold. Recheck the original
    // ownership proof before programming if that counter changed.
    if(rotate && frame()!=overlap.after && (!releasePrevious() || !readyToFlip()))return false;
    queued.protectedSlot=overlap.held;
    queued.begin(addr(n),half);
    if(wide==half)overlap.arm();
    else overlap.armed=false;
    return true;
}
extern "C" void hes_dpu_gpu_latched(){
    static unsigned copies;
    if(++copies<=2 || !(copies&(copies-1)))log3("A2D",flips,copies,wide);
}
#endif
