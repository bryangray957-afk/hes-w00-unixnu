// SPDX-License-Identifier: BSD-2-Clause-Patent
// Single-port HES-W00 host. Controller interface and register ordering after
// IcelandDwc3.cpp, secondary interrupters and wake policy after BaldurUsb.cpp.
#include "OriginalUsbXhciABI.h"
#include <IOKit/IOLib.h>
#include <IOKit/IODeviceMemory.h>
#include <IOKit/IOMapper.h>
#include <IOKit/IOPlatformExpert.h>
#include <libkern/OSKextLib.h>
#include <kern/clock.h>
#include <kern/thread_call.h>
#include "HesTypeC.h"
#include "HesConnectorInfo.h"
#include "HesHostPower.h"
#include "HesHostPages.h"
#include "HesHostMapper.inc"

extern "C" {
extern kmod_info_t g_kernel_kmod_info;
extern const uint8_t hesXhciBase[] __asm__("__ZN12AppleUSBXHCI10gMetaClassE");
boolean_t ml_set_interrupts_enabled(boolean_t);
IOReturn armcpu_spi_attach(uint32_t,bool,void (*)(void *),void *,uint32_t *,uint64_t *);
IOReturn armcpu_spi_mask(uint32_t,bool);
void hes_record(const char *);
void hes_host_static_init() __asm__("__GLOBAL__sub_I_HesHost.cpp");
unsigned hes_typec_state();
uintptr_t hesHostPhysical(uintptr_t) __asm__("_ml_vtophys");
extern unsigned hes_panel_dark;
}
namespace {
constexpr unsigned line=32+0x85,bytes=0x8000;
constexpr uint64_t controller=0xa600000;
using Page=volatile uint32_t *;
static inline void fence(){__asm__ volatile("dsb sy" ::: "memory");}
static void logHost(unsigned stage,unsigned a=0,unsigned b=0,unsigned c=0){
    char msg[96];
    snprintf(msg,sizeof msg,"MARK DAILY XHCI %u %u %u %u",stage,a,b,c);
    hes_record(msg);
}
}

// DWC_usb31 MMIO requires two 32-bit accesses with the latch word last.
// Use the original 32-bit accessor, including its ordering and I/O tracing.
class HesDwc3Xhci final : public AppleUSBXHCI {
    OSDeclareDefaultStructors(HesDwc3Xhci)
    unsigned epoch=0,capLength=0,ports=0,guarded=0;
public:
    void watchRoot(Page base,unsigned expected){
        capLength=base[0]&255;
        ports=base[1]>>24;
        __atomic_store_n(&epoch,expected,__ATOMIC_RELEASE);
    }
    void retireRoot(){__atomic_store_n(&epoch,0u,__ATOMIC_RELEASE);}
    unsigned heldU3()const{return __atomic_load_n(&guarded,__ATOMIC_RELAXED);}
    uint32_t XHCI_DESIRED_POWER() override {return 3;}
    uint64_t XHCI_READ64(void *base,uint32_t off) override {
        Page p=reinterpret_cast<Page>(static_cast<uint8_t *>(base)+off);
        uint32_t lo=p[0];
        return lo|(uint64_t(p[1])<<32);
    }
    void XHCI_WRITE32(void *base,uint32_t off,uint32_t value) override {
        using Power=hesusb::RootPower;
        if(Power::suspend(value)){
            const unsigned expected=__atomic_load_n(&epoch,__ATOMIC_ACQUIRE);
            auto *p=reinterpret_cast<Page>(static_cast<uint8_t *>(base)+off);
            if(expected && !__atomic_load_n(&hes_panel_dark,__ATOMIC_ACQUIRE) &&
               hes_typec_state()==expected &&
               Power::root(controller,capLength,ports,hesHostPhysical(uintptr_t(p))) &&
               Power::connected(*p) && __atomic_load_n(&epoch,__ATOMIC_ACQUIRE)==expected &&
               hes_typec_state()==expected){
                value&=~Power::strobe;
                __atomic_fetch_add(&guarded,1u,__ATOMIC_RELAXED);
            }
        }
        AppleUSBXHCI::XHCI_WRITE32(base,off,value);
    }
    void XHCI_WRITE64(void *base,uint32_t off,uint64_t value) override {
        Page p=reinterpret_cast<Page>(static_cast<uint8_t *>(base)+off);
        p[1]=uint32_t(value>>32);fence();p[0]=uint32_t(value);fence();
    }
};
OSDefineMetaClassAndStructors(HesDwc3Xhci,AppleUSBXHCI)

class HesUsbHostNub;
namespace {
// armcpu_spi_attach retains the trampoline until shutdown. No pointer to
// a detached IOService is stored in the GIC handler or the timer context.
HesUsbHostNub *active;
unsigned running;
bool installed;
thread_call_t pollCall;
}

class HesUsbHostNub final : public IOService {
    OSDeclareDefaultStructors(HesUsbHostNub)
    struct Source {
        OSObject *target;
        void *refcon;
        IOInterruptAction handler;
        unsigned enabled,busy;
    };
    Source source[3]{};
    Page runtime=nullptr;
    unsigned calls[3]{};
    unsigned warm=0;
    bool powerJoined=false;
    bool live() const {return __atomic_load_n(&active,__ATOMIC_ACQUIRE)==this;}
    bool deliver(unsigned index){
        auto &s=source[index];
        if(!__atomic_load_n(&s.enabled,__ATOMIC_ACQUIRE))return false;
        __atomic_fetch_add(&s.busy,1u,__ATOMIC_SEQ_CST);
        bool fire=__atomic_load_n(&s.enabled,__ATOMIC_SEQ_CST) && s.handler;
        if(fire){
            __atomic_fetch_add(calls+index,1u,__ATOMIC_RELAXED);
            s.handler(s.target,s.refcon,this,int(index));
        }
        __atomic_fetch_sub(&s.busy,1u,__ATOMIC_RELEASE);
        return fire;
    }
    bool secondaries()const{
        return __atomic_load_n(&source[1].enabled,__ATOMIC_ACQUIRE) ||
               __atomic_load_n(&source[2].enabled,__ATOMIC_ACQUIRE);
    }
    void arm(unsigned us){
        if(!live() || !pollCall || !secondaries())return;
        uint64_t deadline;
        clock_interval_to_deadline(us,kMicrosecondScale,&deadline);
        thread_call_enter_delayed(pollCall,deadline);
    }
    static void primary(void *){
        __atomic_fetch_add(&running,1u,__ATOMIC_SEQ_CST);
        auto *n=__atomic_load_n(&active,__ATOMIC_SEQ_CST);
        if(!n || !n->deliver(0))armcpu_spi_mask(line,true);
        else if(n->secondaries()){
            __atomic_store_n(&n->warm,80u,__ATOMIC_RELEASE);
            if(pollCall)thread_call_enter(pollCall);
        }
        __atomic_fetch_sub(&running,1u,__ATOMIC_RELEASE);
    }
    static void poll(thread_call_param_t,thread_call_param_t){
        struct InFlight {
            InFlight(){__atomic_fetch_add(&running,1u,__ATOMIC_SEQ_CST);}
            ~InFlight(){__atomic_fetch_sub(&running,1u,__ATOMIC_RELEASE);}
        } busy;
        auto *n=__atomic_load_n(&active,__ATOMIC_SEQ_CST);
        if(!n || !n->runtime || !n->secondaries())return;
        // IP, including temporarily masked IP, belongs to AppleUSBXHCI.
        // Never clear it on the driver's behalf or consume the event TRBs.
        bool work=false;
        for(unsigned i=1;i<3;i++){
            if(!__atomic_load_n(&n->source[i].enabled,__ATOMIC_ACQUIRE))continue;
            unsigned iman=n->runtime[8*(1+i)];
            if(iman==~0u || !(iman&1))continue;
            const boolean_t saved=ml_set_interrupts_enabled(FALSE);
            work|=n->deliver(i);
            ml_set_interrupts_enabled(saved);
        }
        unsigned w=__atomic_load_n(&n->warm,__ATOMIC_ACQUIRE);
        if(work)__atomic_store_n(&n->warm,80u,__ATOMIC_RELEASE);
        else if(w)__atomic_compare_exchange_n(&n->warm,&w,w-1,false,__ATOMIC_ACQ_REL,__ATOMIC_RELAXED);
        n->arm(work || w?125:4000);
    }
    static bool valid(int i){return i>=0 && i<3;}
    void mask(){
        if(live() && installed)
            armcpu_spi_mask(line,!__atomic_load_n(&source[0].enabled,__ATOMIC_ACQUIRE));
    }
public:
    bool joinPower(){
        static IOPMPowerState states[2]={
            {1,0,0,0,0,0,0,0,0,0,0,0},
            {1,kIOPMDeviceUsable,kIOPMPowerOn,0,0,0,0,0,0,0,0,0}
        };
        auto *platform=IOService::getPlatform();
        if(!platform || getProvider()!=platform || powerJoined)return false;
        // Publish a usable parent before AppleUSBXHCI joins the tree.
        // This is the software PM tree, not a Type-C supply or role swap.
        PMinit();powerJoined=true;
        platform->joinPMtree(this);
        if(registerPowerDriver(this,states,2)!=kIOReturnSuccess)return false;
        makeUsable();
        const auto normal=changePowerStateTo(1);
        const auto client=changePowerStateToPriv(1);
        return normal==kIOReturnSuccess && client==kIOReturnSuccess;
    }
    void leavePower(){
        if(powerJoined){powerJoined=false;PMstop();}
    }
    bool route(Page regs){
        if(!regs || __atomic_load_n(&active,__ATOMIC_ACQUIRE))return false;
        const unsigned off=regs[6]&~31u,info=regs[1];
        if(off<0x20 || off>bytes-0x80 || info==~0u || ((info>>8)&2047)<3)return false;
        runtime=regs+off/4;
        if(!pollCall)pollCall=thread_call_allocate_with_options(
            poll,nullptr,THREAD_CALL_PRIORITY_HIGH,THREAD_CALL_OPTIONS_ONCE);
        if(!pollCall)return false;
        if(!installed){
            if(armcpu_spi_attach(line,false,primary,nullptr,nullptr,nullptr)!=kIOReturnSuccess)return false;
            installed=true;
        }
        if(armcpu_spi_mask(line,true)!=kIOReturnSuccess)return false;
        __atomic_store_n(&active,this,__ATOMIC_RELEASE);
        return true;
    }
    void drain(){
        if(!live())return;
        armcpu_spi_mask(line,true);
        __atomic_store_n(&active,nullptr,__ATOMIC_SEQ_CST);
        while(__atomic_load_n(&running,__ATOMIC_ACQUIRE))IOSleep(1);
        if(pollCall){
            thread_call_cancel_wait(pollCall);
            thread_call_cancel(pollCall);
        }
        runtime=nullptr;
        logHost(8,calls[0],calls[1],calls[2]);
    }
    IOReturn getInterruptType(int i,int *type) override {
        if(!type || !valid(i))return kIOReturnNoInterrupt;
        *type=i?kIOInterruptTypeEdge:kIOInterruptTypeLevel;
        return kIOReturnSuccess;
    }
    IOReturn registerInterrupt(int i,OSObject *t,IOInterruptAction h,void *r) override {
        if(!valid(i) || !h || !live())return kIOReturnNoInterrupt;
        auto &s=source[i];
        if(s.handler)return kIOReturnNoResources;
        s.target=t;s.refcon=r;s.handler=h;
        return kIOReturnSuccess;
    }
    IOReturn enableInterrupt(int i) override {
        if(!valid(i) || !source[i].handler || !live())return kIOReturnNoInterrupt;
        __atomic_store_n(&source[i].enabled,1u,__ATOMIC_RELEASE);
        if(i)arm(125);else mask();
        return kIOReturnSuccess;
    }
    IOReturn disableInterrupt(int i) override {
        if(!valid(i))return kIOReturnNoInterrupt;
        __atomic_store_n(&source[i].enabled,0u,__ATOMIC_SEQ_CST);
        if(!i)mask();
        return kIOReturnSuccess;
    }
    IOReturn unregisterInterrupt(int i) override {
        if(!valid(i))return kIOReturnNoInterrupt;
        disableInterrupt(i);
        auto &s=source[i];
        while(__atomic_load_n(&s.busy,__ATOMIC_ACQUIRE))IOSleep(1);
        s.handler=nullptr;s.target=nullptr;s.refcon=nullptr;
        return kIOReturnSuccess;
    }
};
OSDefineMetaClassAndStructors(HesUsbHostNub,IOService)

namespace {
hesusb::ObservedHost observed;
hesusb::ObservedDevice peripheral;
static_assert(unsigned(hesusb::Role::Host)==4 && unsigned(hesusb::Role::Device)==3 &&
              unsigned(hesusb::Role::Detached)==1 && unsigned(hesusb::Role::Display)==5);
struct HostTree {
    unsigned devices,interfaces,hid,disks,requested,awake;
    unsigned signature() const {
        return (devices&255)|((interfaces&255)<<8)|((hid&255)<<16)|((disks&255)<<24);
    }
    void visit(IOService *p,unsigned depth){
        if(!p || depth>12 || p->isInactive())return;
        OSIterator *it=p->getChildIterator(gIOServicePlane);
        if(!it)return;
        while(auto *o=it->getNextObject()){
            auto *s=OSDynamicCast(IOService,o);
            if(!s || s->isInactive() || s->metaCast("IOUserClient"))continue;
            const bool port=s->metaCast("AppleUSBHostPort")!=nullptr;
            const bool dev=s->metaCast("IOUSBHostDevice")!=nullptr;
            const bool hub=s->metaCast("AppleUSBHub") || s->metaCast("AppleUSBHostHub");
            const bool iface=s->metaCast("IOUSBHostInterface")!=nullptr;
            const bool input=s->metaCast("IOUSBHostHIDDevice") || s->metaCast("AppleUserHIDDevice");
            if(dev)devices++;
            if(iface)interfaces++;
            if(input)hid++;
            if(s->metaCast("IOBlockStorageDevice"))disks++;
            // Only this host subtree. Let IOPM order and acknowledge the
            // transitions. Never synthesize driver setPowerState callbacks.
            if((port || dev || hub || iface || input) && s->getProperty("IOPowerManagement") &&
               !__atomic_load_n(&hes_panel_dark,__ATOMIC_ACQUIRE)){
                const unsigned long want=port?3UL:dev?2UL:s->maxCapabilityForDomainState(kIOPMPowerOn);
                const bool first=!s->getProperty("HESUSBPortReady");
                const auto change=hesusb::RootPower::request(*s,want,first);
                if(change)++requested;
                if(change==2){
                    ++awake;
                    if(first)s->setProperty("HESUSBPortReady",kOSBooleanTrue);
                }
            }
            visit(s,depth+1);
        }
        it->release();
    }
};
HesUsbHostNub *owner;
HesDwc3Xhci *driver;
HesHostMapper *dma;
bool dmaStarted;
struct DmaStats {
    bool have=false;
    unsigned mapped=0,returned=0,rejected=0;
} dmaStats;
static bool startMapper(HesUsbHostNub *nub,const hesusb::HostBinding &link){
    auto *platform=IOService::getPlatform();
    if(!platform || dma)return false;
    dma=OSTypeAlloc(HesHostMapper);
    if(!dma || !dma->init() || !dma->configure(link) || !dma->attach(platform))return false;
    dmaStarted=dma->start(platform);
    if(!dmaStarted || !nub->setProperty("iommu-parent",dma))return false;
    // Check the exact provider lookup used by 26C5035r before allowing
    // AppleUSBXHCI to create even the first command ring.
    auto *match=IOMapper::copyMapperForDevice(nub);
    const bool valid=match==dma;
    OSSafeReleaseNULL(match);
    return valid;
}
static bool stopMapper(bool canDetach){
    if(!dma)return true;
    dma->disconnect(dmaStats.mapped,dmaStats.returned,dmaStats.rejected);
    dmaStats.have=true;
    if(!canDetach)return false;
    if(auto *p=dma->getProvider()){
        if(dmaStarted)dma->stop(p);
        dma->detach(p);
    }
    dmaStarted=false;
    OSSafeReleaseNULL(dma);
    return dmaStats.mapped==dmaStats.returned;
}
int registered;
// The only wired log channel is unavailable for the entire OTG session.
// Retain an actual observation with endpoints and replay it when the
// computer reconnects. Do not infer a transfer rate from the PHY clock.
struct Seen {
    unsigned tree,port[2],sequence,changes;
    unsigned requested,awake,heldU3;
    void sample(unsigned signature,unsigned a,unsigned b){
        ++changes;
        if(!signature && !(a&1) && !(b&1))return;
        if(a==~0u || b==~0u)return;
        tree=signature;port[0]=a;port[1]=b;
    }
} seen;
}
extern "C" unsigned hes_dp_state(unsigned);
extern "C" unsigned hes_typec_flags(unsigned);
extern "C" unsigned hes_dp_link_stage(unsigned);
extern "C" bool hes_live_scanout(HesConnectorInfo *);
extern "C" bool hes_connector_publish(HesConnectorInfo *);
extern "C" unsigned hes_usb_state();
extern "C" void hes_device_link(unsigned speed){
    peripheral.post(hes_typec_state(),speed);
}
// Called from the once-per-second services snapshot. Do not open an
// endpoint or dereference a USB/DP service from the monitoring thread.
extern "C" void hes_connector_tick(){
    static HesConnectorInfo last{};
    HesConnectorInfo info{};
    info.version=3;
    info.result=hes_usb_state();
    info.session=hes_typec_state();
    info.alt=hes_dp_state(info.session);
    info.flags=hes_typec_flags(info.session);
    if(info.alt&0x200u)info.displayStep=hes_dp_link_stage(info.session);
    if(!peripheral.fill(info) || !observed.fill(info))return;
    if((info.alt&0x200u) && !hes_live_scanout(&info))return;
    if(info.session!=hes_typec_state() || info.alt!=hes_dp_state(info.session))return;
    if(memcmp(&last,&info,sizeof info) && hes_connector_publish(&info))last=info;
}
extern "C" void hes_dp_report();
extern "C" void hes_dp_link_history();
extern "C" void hes_wcd_history();
extern "C" void hes_host_report(){
    hes_wcd_history();
    hes_dp_link_history();
    hes_dp_report();
    if(dmaStats.have){
        logHost(13,dmaStats.mapped,dmaStats.returned,dmaStats.rejected);
        dmaStats={};
    }
    if(!seen.changes || owner || driver)return;
    logHost(15,seen.requested,seen.awake,seen.heldU3);
    char msg[96];
    snprintf(msg,sizeof msg,"MARK DAILY OTG %u %u %u %u %u",seen.sequence,seen.changes,
             seen.tree,seen.port[0],seen.port[1]);
    hes_record(msg);
    seen={};
}

// Called on the single USB worker. Registration is late because the USB
// family may not be loaded at early boot. Never run class constructors twice.
extern "C" int hes_host_ready(bool request){
    if(owner || driver || dma || registered<0)return -1;
    if(registered>0)return 1;
    auto *key=OSSymbol::withCString("AppleUSBXHCI");
    if(!key)return -1;
    auto *meta=OSMetaClass::getMetaClassWithName(key);
    if(!meta && request){
        OSReturn rc=OSKextLoadKextWithIdentifier("com.apple.driver.usb.AppleUSBXHCI");
        logHost(1,unsigned(rc));
        meta=OSMetaClass::getMetaClassWithName(key);
    }
    key->release();
    if(!meta)return 0; // pre-linked collection may still be coming online
    if(reinterpret_cast<const void *>(meta)!=hesXhciBase ||
       meta->getClassSize()!=sizeof(AppleUSBXHCI)){
        logHost(2,meta->getClassSize(),sizeof(AppleUSBXHCI));
        return -1;
    }
    void *handle=OSMetaClass::preModLoad(g_kernel_kmod_info.name);
    if(!handle)return -1;
    registered=-1;
    hes_host_static_init();
    if(OSMetaClass::postModLoad(handle)!=0)return -1;
    registered=1;
    return 1;
}

extern "C" bool hes_host_stop(){
    observed.post(0,0,0,0);
    if(!owner)return stopMapper(!driver) && !driver;
    if(driver)driver->retireRoot();
    // Apple must finish all client and storage termination while the DMA
    // context and interrupts are still live. Refuse to recycle a busy nub.
    if(!owner->terminate(kIOServiceSynchronous) ||
       (driver && driver->getProvider()==owner)){
        (void)stopMapper(false);
        logHost(9);
        return false;
    }
    owner->drain();
    if(driver)seen.heldU3=driver->heldU3();
    owner->leavePower();
    OSSafeReleaseNULL(driver);
    owner->removeProperty("iommu-parent");
    OSSafeReleaseNULL(owner);
    return stopMapper(true);
}
extern "C" bool hes_host_start(Page base,unsigned expected,const hesusb::HostBinding *link,unsigned *step){
    *step=1;
    if(registered!=1 || owner || dma || !link || !base || hes_typec_state()!=expected ||
       hesusb::roleOf(expected)!=hesusb::Role::Host)return false;
    *step=3;
    auto *nub=OSTypeAlloc(HesUsbHostNub);
    auto *range=IODeviceMemory::withRange(controller,bytes);
    OSArray *memory=range?OSArray::withCapacity(1):nullptr;
    const uint32_t bus=0;
    auto *number=OSData::withBytes(&bus,sizeof bus);
    bool prepared=nub && nub->init() && memory && memory->setObject(range) && number;
    if(prepared){
        nub->setDeviceMemory(memory);
        nub->setName("usb-host0");
        nub->setProperty("bus-number",number);
        prepared=nub->attach(IOService::getPlatform());
    }
    OSSafeReleaseNULL(number);
    OSSafeReleaseNULL(memory);
    OSSafeReleaseNULL(range);
    if(!prepared){OSSafeReleaseNULL(nub);logHost(3);return false;}
    owner=nub;
    *step=14;
    if(!startMapper(nub,*link)){logHost(14);return false;}
    *step=11;
    if(!nub->joinPower()){logHost(11);return false;}
    *step=4;
    if(!nub->route(base)){logHost(4,base[1],base[6]);return false;}
    nub->registerService();
    *step=5;
    driver=OSTypeAlloc(HesDwc3Xhci);
    if(!driver || !driver->init() || !driver->attach(nub)){
        logHost(5);return false;
    }
    *step=6;
    driver->watchRoot(base,expected);
    if(hes_typec_state()!=expected || !driver->start(nub)){
        driver->detach(nub);logHost(6);return false;
    }
    *step=12;
    driver->makeUsable();
    const auto normal=driver->changePowerStateTo(3);
    const auto client=driver->changePowerStateToPriv(3);
    for(unsigned i=0;i<15 && hes_typec_state()==expected && driver->getPowerState()<3;i++)
        IOSleep(10);
    logHost(12,unsigned(driver->getPowerState()),unsigned(normal),unsigned(client));
    if(hes_typec_state()!=expected)return false;
    *step=7;
    seen={};seen.sequence=hesusb::generationOf(expected);
    logHost(7,base[0],base[1],base[6]);
    return true;
}
extern "C" void hes_host_observe(Page base,unsigned *last){
    if(!owner || !driver || !base || !last)return;
    HostTree tree{};
    tree.visit(driver,0);
    seen.requested+=tree.requested;
    seen.awake+=tree.awake;
    volatile uint32_t *op=base+(base[0]&255)/4;
    const unsigned p0=op[0x400/4],p1=base[1]>>24>=2?op[0x410/4]:0;
    const unsigned key=tree.signature(),speed=(p0&0x3c03)|((p1&0x3c03)<<16);
    if(key!=last[0] || speed!=last[1]){
        // PORTSC speed is negotiated hardware state, independent of QMP lock.
        last[0]=key;last[1]=speed;
        seen.sample(key,p0,p1);
        if(p0==~0u || p1==~0u)observed.post(0,0,0,0);
        else observed.post((seen.sequence<<3)|unsigned(hesusb::Role::Host),key,p0,p1);
        logHost(10,key,p0,p1);
    }
}
