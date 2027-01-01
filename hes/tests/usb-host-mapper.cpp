// SPDX-License-Identifier: BSD-2-Clause-Patent
// Drive the production IOMapper methods with the actual HES page tables.
// No host IOKit registrations or device access.
#define HES_USB_ROLE_FIXTURE 1
#include "usb-host-pages.cpp"
#include <atomic>
#include <mutex>
#include <thread>
#include <vector>
#include <condition_variable>

using IOByteCount=uint64_t;
using IOReturn=int;
using IOLock=std::mutex;
static bool oom;
static IOLock *IOLockAlloc(){return oom?nullptr:new IOLock;}
static void IOLockLock(IOLock *l){l->lock();}
static void IOLockUnlock(IOLock *l){l->unlock();}
static void IOLockFree(IOLock *l){delete l;}
enum {kIOReturnSuccess=0,kIOReturnBadArgument=-1,kIOReturnNotAttached=-2,kIOReturnUnsupported=-3,
      kIOReturnNoResources=-4,kIOReturnError=-5};
enum {kIODMAMapReadAccess=1,kIODMAMapWriteAccess=2,kIODMAMapPhysicallyContiguous=0x10,
      kIODMAMapPagingPath=0x40,kIODMAMapPageListFullyOccupied=0x100,kIOMemoryMapperNone=0x800};
struct IOService {};
struct IODMAMapSpecification {uint64_t alignment;uint8_t numAddressBits;};
struct IODMACommand {};
struct IODMAMapPageList {};
struct IOMemoryDescriptor {
    uint64_t first=Memory::base+0x40000000,length=32768;
    bool fail=false;
    uint64_t getLength(){return length;}
    uint64_t getPhysicalSegment(uint64_t offset,IOByteCount *n,unsigned option){
        assert(option==kIOMemoryMapperNone && offset<length);
        if(fail)return 0;
        *n=4096-(offset&4095);
        return first+(offset/4096)*0x20000+(offset&4095);
    }
};
struct IOMapper {
    bool fIsSystem=true;
    virtual void free(){}
    virtual ~IOMapper()=default;
    virtual bool initHardware(IOService *)=0;
    virtual uint64_t getPageSize()const=0;
    virtual IOReturn iovmMapMemory(IOMemoryDescriptor *,uint64_t,uint64_t,uint32_t,
        const IODMAMapSpecification *,IODMACommand *,const IODMAMapPageList *,uint64_t *,uint64_t *)=0;
    virtual IOReturn iovmUnmapMemory(IOMemoryDescriptor *,IODMACommand *,uint64_t,uint64_t)=0;
    virtual IOReturn iovmInsert(uint32_t,uint64_t,uint64_t,uint64_t,uint64_t)=0;
    virtual uint64_t mapToPhysicalAddress(uint64_t)=0;
};
#define OSDeclareDefaultStructors(X)
#define OSDefineMetaClassAndStructors(X,Y)
#include "../usb/HesHostMapper.inc"
struct Session {
    T pages;
    bool timedOut=false;
    std::mutex gate;
    std::condition_variable signal;
    bool hold=false,entered=false;
    Session(){assert(pages.prepare(Memory::base,Memory::base+(8ULL<<30),14));}
    ~Session(){pages.release();Memory::reset();}
    bool valid(){return true;}
    bool revoke(uint64_t bus,uint64_t bytes){
        assert(bus>=T::base && bytes && !(bytes&4095));
        std::unique_lock<std::mutex> lock(gate);
        entered=true;signal.notify_all();
        signal.wait(lock,[this]{return !hold;});
        return !timedOut;
    }
    hesusb::HostBinding binding(){
        return {this,[](void *arg,const hesusb::HostRequest &r,uint64_t &address,uint64_t &size){
            auto &s=*static_cast<Session *>(arg);
            return s.pages.map(r,address,size,[](unsigned){return true;},s);
        },[](void *arg,uintptr_t md,uintptr_t command,uint64_t address,uint64_t length){
            auto &s=*static_cast<Session *>(arg);
            return s.pages.unmap(md,command,address,length,s);
        },[](void *arg,uint64_t bus){return static_cast<Session *>(arg)->pages.physical(bus);}};
    }
};
int main(){
    HesHostMapper mapper;
    IOMemoryDescriptor md,other;
    IODMACommand cmd,wrong;
    IODMAMapSpecification spec{64,32};
    IODMAMapPageList plist;
    unsigned issued=0,returned=0,rejected=0;
    uint64_t a=0,n=0;
    auto map=[&](unsigned flags=3,uint64_t off=128,uint64_t size=8192){
        return mapper.iovmMapMemory(&md,off,size,flags,&spec,&cmd,&plist,&a,&n);
    };
    {
        Session s;
        assert(!mapper.configure({}));
        oom=true;assert(!mapper.configure(s.binding()));oom=false;
        assert(mapper.configure(s.binding()) && !mapper.fIsSystem && !mapper.configure(s.binding()));
        assert(static_cast<IOMapper &>(mapper).initHardware(nullptr) && mapper.getPageSize()==4096);
        assert(mapper.iovmInsert(1,T::base,0,md.first,4096)==kIOReturnUnsupported);
        assert(map(0)==kIOReturnUnsupported);
        for(unsigned denied:{0x20u,0x80u,0x200u,0x80000000u})assert(map(denied|1)==kIOReturnUnsupported);
        assert(map(3,UINT64_MAX,1)==kIOReturnBadArgument && !a && !n);
        assert(map(3,0,md.length+1)==kIOReturnBadArgument);
        assert(mapper.iovmMapMemory(&md,0,4096,3,&spec,nullptr,&plist,&a,&n)==kIOReturnBadArgument);
        assert(mapper.iovmMapMemory(&md,0,4096,3,&spec,&cmd,nullptr,nullptr,&n)==kIOReturnBadArgument);
        assert(mapper.iovmUnmapMemory(nullptr,&cmd,0,0)==kIOReturnBadArgument);
        spec.numAddressBits=30;assert(map()==kIOReturnNoResources);
        spec.numAddressBits=31;spec.alignment=4096;assert(map()==kIOReturnNoResources);
        spec.alignment=64;md.fail=true;assert(map()==kIOReturnNoResources && !n && !a);md.fail=false;
        assert(map(1|kIODMAMapPagingPath)==0 && n==8192 && !(a&63) && (s.pages.descriptor(a)&0x80));
        assert(mapper.mapToPhysicalAddress(a)==md.first+128);
        assert(mapper.mapToPhysicalAddress(a+4096)==md.first+0x20000+128);
        assert(!mapper.mapToPhysicalAddress(a+3*4096));
        assert(mapper.iovmUnmapMemory(&other,&cmd,a,n)==kIOReturnError);
        assert(mapper.iovmUnmapMemory(&md,&wrong,a,n)==kIOReturnError);
        assert(mapper.iovmUnmapMemory(&md,&cmd,a,n-1)==kIOReturnError);
        assert(mapper.iovmUnmapMemory(&md,&cmd,a,n)==0 && !mapper.mapToPhysicalAddress(a));
        assert(mapper.iovmUnmapMemory(&md,&cmd,a,n)==kIOReturnError);
        std::vector<std::thread> threads;
        for(unsigned i=0;i<8;i++)threads.emplace_back([&,i]{
            IOMemoryDescriptor own;own.first+=(i+1)*0x400000;
            IODMACommand command;
            for(unsigned j=0;j<256;j++){
                uint64_t bus=0,len=0;
                assert(!mapper.iovmMapMemory(&own,0,4096,kIODMAMapPageListFullyOccupied|3,
                    nullptr,&command,nullptr,&bus,&len));
                assert(bus && len==4096 && mapper.mapToPhysicalAddress(bus)==own.first);
                assert(!mapper.iovmUnmapMemory(&own,&command,bus,len));
            }
        });
        for(auto &t:threads)t.join();
        assert(!s.pages.nleases && !s.pages.fault());
        // Drain is blocked behind a live revoke. No sleep-based test race.
        s.entered=false;s.hold=true;
        assert(!map(3|kIODMAMapPhysicallyContiguous,0,4096));
        std::thread release([&]{assert(!mapper.iovmUnmapMemory(&md,&cmd,a,n));});
        {
            std::unique_lock<std::mutex> lock(s.gate);
            s.signal.wait(lock,[&]{return s.entered;});
        }
        std::atomic<bool> starting{false},done{false};
        std::thread unplug([&]{starting=true;mapper.disconnect(issued,returned,rejected);done=true;});
        while(!starting.load())std::this_thread::yield();
        assert(!done);
        {std::lock_guard<std::mutex> lock(s.gate);s.hold=false;s.signal.notify_all();}
        release.join();unplug.join();
        assert(done && issued==2050 && returned==issued && rejected==12 && !s.pages.nleases);
    }
    // Retained Apple clients must never follow the former stack cookie.
    assert(mapper.iovmUnmapMemory(&md,&cmd,a,n)==kIOReturnNotAttached);
    assert(!mapper.mapToPhysicalAddress(a));
    assert(map()==kIOReturnNotAttached && !a && !n);
    mapper.free();
    {
        Session s;
        HesHostMapper failed;
        assert(failed.configure(s.binding()));
        assert(!failed.iovmMapMemory(&md,0,4096,3,nullptr,&cmd,nullptr,&a,&n));
        s.timedOut=true;
        assert(failed.iovmUnmapMemory(&md,&cmd,a,n)==kIOReturnError);
        assert(!failed.mapToPhysicalAddress(a) && s.pages.fault()==4 && s.pages.nleases==1);
        assert(failed.iovmMapMemory(&md,0,4096,3,nullptr,&cmd,nullptr,&a,&n)==kIOReturnNoResources);
        failed.disconnect(issued,returned,rejected);
        assert(issued==1 && !returned && rejected==2);failed.free();
    }
    puts("HES non-system IOMapper: 2050 leases, 8 threads, exact revoke, unplug drain, late calls and timeout OK");
}
