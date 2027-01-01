// Private, single-issuer display VM. No addresses, command buffers or GPU-writable
// display pages are exported to user space. Only the primary work loop calls in.
// Use the driver's existing VM switch, manifest validation, HFI and fence code.
namespace hesblit {
constexpr uint64_t bytes8=1440ull*2304*4, bytes16=bytes8*2, commands=0x50000000;
static_assert(words*4<=4096 && bytes16<=stride && target(outputs-1)+bytes16<0x60000000);

static IOReturn prepareSource(IOMemoryDescriptor *desc,size_t bytes,unsigned bits,
                              NativeAdrenoPreparedImport *out){
    // Descriptor-backed import, deliberately no task VA. Never create a
    // cacheable CPU alias of the source. The normal import owns the pin.
    if(!desc || (bytes!=bytes8 && bytes!=bytes16) || bits<32 || bits>48 ||
       desc->getLength()!=bytes || desc->prepare()!=kIOReturnSuccess)return kIOReturnBadArgument;
    desc->retain();
    out->attempted=true;
    out->bytes=bytes;
    out->bits=bits;
    const uint64_t limit=1ull<<bits;
    const bool read_only=true;
    // HES_PREPARED_SPANS
}

struct Mapping {
    NativeAdrenoMemory memory;
    uint64_t handle=0;
    uint32_t last=0;
};
struct Engine {
    NativeAdrenoProcessVm *space=nullptr;
    NativeAdrenoSubmitManifest manifest{};
    Mapping ib,src[inputs],dst[outputs];
    uint32_t serial=0;
    unsigned failures=0;
    bool stopped=false;

    bool failed(unsigned stage,IOReturn rc){
        if(++failures<=2 || !(failures&(failures-1))){
            char line[80];
            snprintf(line,sizeof line,"MARK DPU A2D_FAIL %x %x %x",stage,unsigned(rc),failures);
            hes_record(line);
        }
        return false;
    }
    IOReturn allocate(Mapping &m,uint64_t va,size_t bytes,unsigned permissions){
        if(m.handle)return kIOReturnSuccess;
        auto rc=m.memory.allocate(bytes,g.output_bits,false,bytes);
        if(!rc)rc=m.memory.declareSynchronized();
        if(!rc)rc=space->vm()->map(&m.memory,0,va,permissions,0,2,&m.handle);
        if(rc && m.memory.backed() && !m.memory.deviceReferences())(void)m.memory.release();
        return rc;
    }
    // A pin can fault pages in. Do it outside g.lock, while the display
    // still owns the validated head. Recheck all producers after relocking.
    bool reusable(IOMemoryDescriptor *desc,unsigned &i){
        i=0;
        for(unsigned k=0;k<inputs;++k){
            auto &m=src[k];
            if(m.handle && m.memory.importedDescriptor()==desc){
                i=k;
                return m.memory.bytes()==desc->getLength() && (!m.memory.ownerUncached() ||
                       NativeAdrenoPagesUncached(m.memory.spans(),m.memory.spanCount()));
            }
            if(!m.handle || (src[i].handle && serial-m.last>serial-src[i].last))i=k;
        }
        return false;
    }
    IOReturn install(unsigned i,NativeAdrenoPreparedImport &pin,NativeAdrenoSystemPages &old){
        if(!pin.held() || !pin.read_only || !pin.span_count || pin.bits!=g.output_bits)
            return kIOReturnBadArgument;
        Mapping &m=src[i];
        if(m.handle){
            auto rc=space->vm()->unmap(m.handle);
            if(rc)return rc;
            m.handle=0;
        }
        if(m.memory.backed()){
            auto rc=m.memory.releaseSystemInto(&old);
            if(rc)return rc;
        }
        auto rc=m.memory.importTask(nullptr,0,pin.bytes,g.output_bits,pin.bytes,&pin);
        if(rc)return rc;
        return space->vm()->map(&m.memory,0,source(i),1,0,2,&m.handle);
    }
    bool copy(IOMemoryDescriptor *desc,bool half,unsigned out,IOMemoryDescriptor **result,
              unsigned in,NativeAdrenoPreparedImport &pin,NativeAdrenoSystemPages &old,bool &pending){
        if(stopped || !g.published || !g.submit || !g.context ||
           g.submit->poisoned() || g.submit->preemptDead())return false;
        // Only a live producer can request an early, bounded recheck.
        // No blit has been submitted at any of the pending exits.
        if(g.retire_in_flight){pending=true;return false;}
        const int progress=hesGmuProgress(false);
        if(progress!=1){pending=progress==0;return false;}
        // No writer can appear between this check and completion. In particular
        // we must not use the absence of a direct-scanout proof as a read fence.
        uint32_t issued=0,retired=0,done[2]={};
        if(!g.submit->fenceProgress(&issued,&retired))return false;
        if(issued!=retired){pending=true;return false;}
        if(g.submit->retireCompleted())return false;
        if(g.submit->outstanding()!=0){pending=true;return false;}
        auto rc=space?kIOReturnSuccess:g.context->createVm(&space);
        if(rc || !space)return failed(1,rc);
        if((rc=allocate(ib,commands,4096,1)))return failed(2,rc);
        auto &output=dst[out];
        if((rc=allocate(output,target(out),bytes16,3)))return failed(3,rc);
        const auto bytes=half?bytes16:bytes8;
        if(pin.held() && (rc=install(in,pin,old)))return failed(4,rc);
        auto &from=src[in];
        if(!from.handle || from.memory.importedDescriptor()!=desc ||
           !from.memory.readOnly() || from.memory.bytes()!=bytes)return false;
        from.last=++serial;
        if(!encode(static_cast<uint32_t *>(ib.memory.mapping()),half,in,out))return false;
        // The cache API accepts whole 4 KiB pages only. The command processor
        // must still execute only the 334 emitted words, never the padding.
        if((rc=ib.memory.publishForDevice(0,ib.memory.bytes(),false,true,NativeAdrenoPhaseWrite)))return failed(5,rc);
        // VM publication covers cached source pages. Write-combined imports
        // need only ordering. Neither destination has a CPU pixel consumer.
        __asm__ volatile("dsb sy" ::: "memory");
        auto &m=manifest;
        m.has_manifest=m.complete=true;
        m.count=3;m.seq=serial;
        m.entries[0]={ib.handle,0,1,1,0};
        m.entries[1]={from.handle,0,uint32_t(bytes/4096),1,0};
        m.entries[2]={output.handle,0,uint32_t(bytes/4096),2,0};
        NativeAdrenoSubmitBuffer job{};
        job.handle=ib.handle;job.iova=commands;job.bytes=words*4;
        uint32_t fence=0;
        const auto epoch=g.submit->recoveryEpoch();
        g.submit->nextOwner(0);
        g.submit->nextPriority(0);
        rc=g.submit->submit(space->vm(),&job,1,0,&fence,&g.clock,&m);
        g.submit->nextPriority(-1);
        if(rc)return failed(6,rc);
        // This owner-zero blit never defers in the single HWSCHED context.
        // A timeout quarantines the private VM. Never reuse an in-flight IB.
        rc=g.submit->wait(fence,&g.clock,50000);
        // Single-ring HWSCHED advances ring 0, not the preemption scheduler's
        // global counter. Require the actual ring timestamp and job release.
        if(rc || !fence || epoch!=g.submit->recoveryEpoch() || g.submit->poisoned() ||
           g.submit->outstanding()!=0 || !g.submit->fenceProgress(&issued,&retired,done) ||
           issued!=fence || retired!=fence || done[0]!=fence){
            stopped=true;
            return failed(7,rc);
        }
        publishSharedStatus();
        __asm__ volatile("dsb sy" ::: "memory");
        *result=output.memory.descriptor();
        return *result!=nullptr;
    }
};
static Engine engine{};
}
extern "C" bool hes_gpu_copy(IOMemoryDescriptor *source,bool half,unsigned slot,
                             IOMemoryDescriptor **result,bool *pending){
    if(!pending)return false;
    *pending=false;
    if(!source || !result || slot>=hesblit::outputs ||
       source->getLength()!=(half?hesblit::bytes16:hesblit::bytes8) ||
       !__atomic_load_n(&g.published,__ATOMIC_ACQUIRE) || !g.lock)return false;
    NativeAdrenoPreparedImport pin{};
    NativeAdrenoSystemPages old{};
    auto &engine=hesblit::engine;
    unsigned in=0;
    IOLockLock(g.lock);
    if(!g.published || engine.stopped){IOLockUnlock(g.lock);return false;}
#ifdef HES_QUEUED_SCANOUT
    // The snapshot engine requires a fully retired ring. Do not pin and
    // walk a new source just to discard it while its producer is pending.
    // A new attempt always retries direct scanout and checks every fence.
    if(g.retire_in_flight || hesGmuPending()){
        *pending=true;
        IOLockUnlock(g.lock);
        return false;
    }
#endif
    if(!engine.reusable(source,in)){
        const auto bits=g.output_bits;
        IOLockUnlock(g.lock);
        const auto rc=hesblit::prepareSource(source,half?hesblit::bytes16:hesblit::bytes8,bits,&pin);
        IOLockLock(g.lock);
        if(rc){
            engine.failed(4,rc);
            IOLockUnlock(g.lock);
            NativeAdrenoMemory::discardImport(&pin);
            return false;
        }
    }
    const bool ok=engine.copy(source,half,slot,result,in,pin,old,*pending);
    IOLockUnlock(g.lock);
    NativeAdrenoMemory::discardImport(&pin);
    NativeAdrenoMemory::discardSystem(&old);
    return ok;
}
