// SPDX-License-Identifier: BSD-2-Clause-Patent
// Private mapper for the HES xHCI nub. There is no system mapper and no
// registration by phandle. A late client only sees a disconnected mapper.
class HesHostMapper final : public IOMapper {
    OSDeclareDefaultStructors(HesHostMapper)
    IOLock *gate=nullptr;
    hesusb::HostBinding binding{};
    unsigned maps=0,unmaps=0,rejected=0;
    struct Lock {
        IOLock *lock;
        explicit Lock(IOLock *p):lock(p){IOLockLock(lock);}
        ~Lock(){IOLockUnlock(lock);}
    };
    bool initHardware(IOService *) override {return gate && binding.cookie && !fIsSystem;}
    static bool segment(void *source,uint64_t offset,uint64_t &pa,uint64_t &bytes){
        IOByteCount n=0;
        // The USB family's buffer descriptor also overrides this method.
        // kIOMemoryMapperNone selects the wired source, never our own IOVA.
        pa=static_cast<IOMemoryDescriptor *>(source)->getPhysicalSegment(offset,&n,kIOMemoryMapperNone);
        bytes=n;
        return n && pa;
    }
public:
    bool configure(const hesusb::HostBinding &link){
        if(gate || !link.cookie || !link.map || !link.unmap || !link.physical)return false;
        fIsSystem=false;
        gate=IOLockAlloc();
        if(!gate)return false;
        binding=link;
        return true;
    }
    void disconnect(unsigned &issued,unsigned &returned,unsigned &errors){
        if(!gate)return;
        Lock guard(gate);
        binding={};
        issued=maps;returned=unmaps;errors=rejected;
    }
    void free() override {
        if(gate){IOLockFree(gate);gate=nullptr;}
        IOMapper::free();
    }
    uint64_t getPageSize()const override {return 4096;}
    IOReturn iovmMapMemory(IOMemoryDescriptor *md,uint64_t offset,uint64_t bytes,
            uint32_t options,const IODMAMapSpecification *spec,IODMACommand *cmd,
            const IODMAMapPageList *,uint64_t *address,uint64_t *length) override {
        if(!address || !length)return kIOReturnBadArgument;
        *address=*length=0;
        if(!gate || !md || !cmd || !bytes || offset>md->getLength() ||
           bytes>md->getLength()-offset)return kIOReturnBadArgument;
        Lock guard(gate);
        if(!binding.cookie)return kIOReturnNotAttached;
        constexpr unsigned allowed=kIODMAMapReadAccess|kIODMAMapWriteAccess|
            kIODMAMapPhysicallyContiguous|kIODMAMapPagingPath|kIODMAMapPageListFullyOccupied;
        if((options&~allowed) || !(options&3u)){
            ++rejected;return kIOReturnUnsupported;
        }
        const hesusb::HostRequest request{
            uintptr_t(md),uintptr_t(cmd),offset,bytes,spec?spec->alignment:1,
            spec && spec->numAddressBits?unsigned(spec->numAddressBits):64u,options&3u,md,segment
        };
        if(!binding.map(binding.cookie,request,*address,*length)){
            *address=*length=0;++rejected;return kIOReturnNoResources;
        }
        ++maps;
        return kIOReturnSuccess;
    }
    IOReturn iovmUnmapMemory(IOMemoryDescriptor *md,IODMACommand *cmd,
                              uint64_t address,uint64_t length) override {
        if(!gate || !md || !cmd)return kIOReturnBadArgument;
        Lock guard(gate);
        if(!binding.cookie)return kIOReturnNotAttached;
        if(!binding.unmap(binding.cookie,uintptr_t(md),uintptr_t(cmd),address,length)){
            ++rejected;return kIOReturnError;
        }
        ++unmaps;
        return kIOReturnSuccess;
    }
    // No caller may insert a physical page outside an IODMACommand.
    IOReturn iovmInsert(uint32_t,uint64_t,uint64_t,uint64_t,uint64_t) override {
        return kIOReturnUnsupported;
    }
    uint64_t mapToPhysicalAddress(uint64_t bus) override {
        if(!gate)return 0;
        Lock guard(gate);
        return binding.cookie?binding.physical(binding.cookie,bus):0;
    }
};
OSDefineMetaClassAndStructors(HesHostMapper,IOMapper)
