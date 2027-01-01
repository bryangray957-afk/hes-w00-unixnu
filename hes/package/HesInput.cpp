#include <IOKit/IOService.h>
#include <IOKit/IOLib.h>
#include <libkern/c++/OSNumber.h>
#include <libkern/c++/OSBoolean.h>
#include "HesBoard.h"
#ifdef HES_DAILY
#include "HesDaily.h"
extern "C" unsigned hes_panel_dark;
#endif
#include "TouchLid.h"
#ifdef HES_GOODIX
#include "HesTouchFilter.h"
#endif
#ifdef HES_HID_QUEUE_DIAG
#include <kern/thread.h>
#include <libkern/c++/OSSerialize.h>
#include <libkern/c++/OSUnserialize.h>
#include "HesHidQueue.h"
#ifdef HES_HID_SLOT_IDS
#include <libkern/c++/OSString.h>
#include "HesHidActivity.h"
extern "C" unsigned hes_dpu_counts[7];
#ifdef HES_DAILY
#include "HesHidSync.h"
extern "C" void hes_desktop_stall(unsigned,unsigned,unsigned);
extern "C" unsigned hes_ws_activity[7],hes_ws_bsd[4],hes_present_counts[7],hes_ws_resources[4];
#endif
#endif
#endif
extern "C" {
IOService *native_hid_input_allocate();
IOService *native_hid_power_key_allocate();
IOService *native_hid_touch_allocate();
volatile uint32_t native_touch_seq,native_touch_count,native_touch_hid_reports;
volatile int native_touch_xs[12], native_touch_ys[12], native_touch_ids[12];
bool native_hid_input_requested() {return false;}
#ifdef HES_GOODIX
#ifdef HES_INTERACTIVE_CPU
void hes_cpu_hint(bool,unsigned);
#ifdef HES_UI_MEMLAT
void hes_cpu_touch_phase(unsigned,unsigned);
#endif
#endif
void hes_record(const char *);
// The user event driver may be republished after login. Repair only
// properties which changed, on this device's own interface and driver.
static bool pairNumber(IORegistryEntry *node,const char *key,unsigned value){
    auto obj=node->copyProperty(key);
    auto number=OSDynamicCast(OSNumber,obj);
    bool ok=number && number->unsigned32BitValue()==value;
    OSSafeReleaseNULL(obj);
    return ok || node->setProperty(key,(unsigned long long)value,32);
}
static bool pairObject(IORegistryEntry *node,const char *key,OSObject *value){
    auto obj=node->copyProperty(key);
    bool ok=obj && obj->isEqualTo(value);
    OSSafeReleaseNULL(obj);
    return ok || node->setProperty(key,value);
}
static bool publishPair(IORegistryEntry *node,OSObject *uuid,OSObject *container){
    return pairObject(node,"Built-In",kOSBooleanTrue) &&
        pairObject(node,"DisplayIntegrated",kOSBooleanTrue) &&
        pairObject(node,"DigitizerCollectionDispatch",kOSBooleanTrue) &&
        pairNumber(node,"PrimaryUsagePage",13) && pairNumber(node,"PrimaryUsage",4) &&
        pairObject(node,"displayUUID",uuid) && pairObject(node,"kUSBContainerID",container);
}
static bool pairDisplay(IORegistryEntry *entry,IOService *device,unsigned depth){
    if(!depth)return false;
    auto it=entry->getChildIterator(gIOServicePlane);
    if(!it)return false;
    bool found=false;
    while(auto obj=it->getNextObject()){
        auto child=OSDynamicCast(IORegistryEntry,obj);
        if(!child)continue;
        if(child->metaCast("IOHIDEventService") || child->metaCast("IOHIDEventDriver")){
            auto uuid=device->copyProperty("displayUUID");
            auto container=device->copyProperty("kUSBContainerID");
            found=uuid && container &&
                (!entry->metaCast("IOHIDInterface") || publishPair(entry,uuid,container)) &&
                publishPair(child,uuid,container);
            OSSafeReleaseNULL(container);
            OSSafeReleaseNULL(uuid);
        }else found=pairDisplay(child,device,depth-1);
        if(found)break;
    }
    it->release();
    return found;
}
extern unsigned hes_diag_touch[5];
static unsigned pairSeen,acceptedSeq,idleLiftSeq;
// A pre-attach press may never have reached HID. A no-op release on the
// HID work loop settles the producer, without inventing a reported lift.
void hes_hid_idle_lift(unsigned seq){
    __atomic_store_n(&idleLiftSeq,seq,__ATOMIC_RELEASE);
}
#ifdef HES_TABLET_UI
// One successful HID down per gesture. No coordinates or contact identifiers.
uint64_t hes_press_tick;
uint64_t hes_drag_tick;
unsigned hes_drag_epoch;
#endif
void native_hid_live_checkpoint(IOService *s){
    if(!s || !pairDisplay(s,s,4))return;
    __atomic_store_n(&hes_diag_touch[1],1u,__ATOMIC_RELAXED);
    if(!__atomic_exchange_n(&pairSeen,1u,__ATOMIC_RELEASE))hes_record("MARK THP PAIRED");
}
// Snapshot pairing before submitReport. This records a past observation,
// not a guarantee that a user event driver is still attached.
unsigned hes_hid_was_paired(){
    return __atomic_load_n(&pairSeen,__ATOMIC_ACQUIRE);
}
void hes_hid_report(unsigned paired,unsigned down,unsigned slots,int status,unsigned sequence){
    if(paired>1 || !slots || slots>10 || down>slots)return;
    if(status)__atomic_add_fetch(&hes_diag_touch[4],1u,__ATOMIC_RELAXED);
    if(paired && !status){
#ifdef HES_TABLET_UI
        static unsigned active;
        const auto was=__atomic_exchange_n(&active,down,__ATOMIC_RELAXED);
        if(down && !was)__atomic_store_n(&hes_press_tick,mach_absolute_time(),__ATOMIC_RELEASE);
        // A successful continuation of a single tip, after filtering.
        // Never count the initial tap, a lift or a transition to two tips.
        if(down==1 && was==1)
            __atomic_store_n(&hes_drag_tick,mach_absolute_time(),__ATOMIC_RELEASE);
        else{
            __atomic_store_n(&hes_drag_tick,0ull,__ATOMIC_RELEASE);
            __atomic_add_fetch(&hes_drag_epoch,1u,__ATOMIC_RELEASE);
        }
#endif
#ifdef HES_INTERACTIVE_CPU
        if(down)hes_cpu_hint(true,0);
#if defined(HES_UI_MEMLAT) && defined(HES_TABLET_UI)
        hes_cpu_touch_phase(was,down);
#endif
#endif
        __atomic_store_n(&acceptedSeq,sequence,__ATOMIC_RELEASE);
        __atomic_add_fetch(&hes_diag_touch[down?2:3],1u,__ATOMIC_RELAXED);
    }
    // One sample per outcome and phase. Never trace coordinates or IDs.
    static unsigned seen;
    const unsigned kind=!down?0u:down==slots?1u:2u;
    const unsigned flag=1u<<(6*paired+3*(status!=0)+kind);
    if(__atomic_load_n(&seen,__ATOMIC_RELAXED)&flag)return;
    if(__atomic_fetch_or(&seen,flag,__ATOMIC_RELAXED)&flag)return;
    char line[64];
    snprintf(line,sizeof(line),"MARK THP REPORT %u %u %u %x",paired,down,slots-down,unsigned(status));
    hes_record(line);
}
#else
void native_hid_live_checkpoint(IOService *) {}
#endif
void native_hid_input_observed(unsigned stage,int status) {
#ifdef HES_GOODIX
    if(stage==6)return; // bounded result markers in hes_hid_report
#endif
    if(stage>=4 && status) IOLog("HES HID stage %u status %x\n",stage,status);
}
}
static IOService *input;
static IOLock *gate;
template<class F> struct Sink {
    F fn=nullptr;
    IOService *ctx=nullptr;
    void set(F f,void *p) {
        IOLockLock(gate);
        fn=f; ctx=static_cast<IOService *>(p);
        IOLockUnlock(gate);
    }
    template<class... Args> bool send(Args... args) {
        if(!gate) return false;
        IOLockLock(gate);
        auto f=fn; auto p=ctx;
        if(p) p->retain();
        IOLockUnlock(gate);
        if(f && p) f(p,args...);
        if(p) p->release();
        return f && p;
    }
};
using Touch=void(*)(void *);
using Keys=void(*)(void *,uint32_t);
static Sink<Touch> touch;
static Sink<Keys> keys;
#ifdef HES_HID_QUEUE_DIAG
static hes::HidQueue hidQueue{};
#ifdef HES_IRQ_DRAIN
extern "C" unsigned hes_irq_drain[6];
#endif
extern "C" bool hes_hid_queue_snapshot(unsigned *out){return hidQueue.snapshot(out);}
static void sampleHidQueue(void *,wait_result_t){
#ifdef HES_IRQ_DRAIN
    unsigned lastMasked=0,lastBudget=0,lastLong=0;
#endif
#ifdef HES_HID_SLOT_IDS
    hes::HidActivity activity{};
#ifdef HES_DAILY
    hes::HidSync sync{};
    unsigned lastRelease=0,lastDisplay=0,lastProbeMs=0;
#endif
#endif
    for(;;){
        IOSleep(1000);
#ifdef HES_IRQ_DRAIN
        // Emit off the IRQ path, including when the HID service is absent.
        auto irq=[](unsigned i){return __atomic_load_n(hes_irq_drain+i,__ATOMIC_ACQUIRE);};
        const unsigned masked=irq(0),budget=irq(2),slow=irq(4);
        if(masked!=lastMasked || budget!=lastBudget ||
           (slow!=lastLong && (lastLong<4 || slow-lastLong>=64))){
            uint64_t ns=0;
            absolutetime_to_nanoseconds(mach_absolute_time(),&ns);
            char line[96];
            snprintf(line,sizeof line,"MARK HIDIRQ %x %x %x %x %x %x %x",
                     unsigned(ns/1000000),masked,irq(1),budget,irq(3),slow,irq(5));
            hes_record(line);
            lastMasked=masked;lastBudget=budget;lastLong=slow;
        }
#endif
        IOLockLock(gate);
        auto root=touch.fn?touch.ctx:nullptr;
        if(root)root->retain();
        IOLockUnlock(gate);
        uint64_t service=0,client=0;
        unsigned values[5]{};
#ifdef HES_HID_SLOT_IDS
        bool driver=false;
        auto state=hes::HidQueue::inspect(root,service,client,values,&driver);
#else
        auto state=hes::HidQueue::inspect(root,service,client,values);
#endif
        OSSafeReleaseNULL(root);
        hidQueue.publish(state,service,client,values);
#ifdef HES_HID_SLOT_IDS
#ifdef HES_DAILY
        if(state!=hes::HidQueue::Ready || !driver || __atomic_load_n(&hes_panel_dark,__ATOMIC_ACQUIRE))
            sync.reset();
#endif
        if(state!=hes::HidQueue::Ready)continue;
        const auto down=__atomic_load_n(&hes_diag_touch[2],__ATOMIC_RELAXED);
        const auto up=__atomic_load_n(&hes_diag_touch[3],__ATOMIC_RELAXED);
        const auto flips=__atomic_load_n(hes_dpu_counts+4,__ATOMIC_RELAXED);
        uint64_t ns=0;
        absolutetime_to_nanoseconds(mach_absolute_time(),&ns);
#ifdef HES_DAILY
        if(driver && !__atomic_load_n(&hes_panel_dark,__ATOMIC_ACQUIRE)){
            auto get=[](const unsigned *p){return __atomic_load_n(p,__ATOMIC_RELAXED);};
            const auto entered=get(hes_ws_activity),locked=get(hes_ws_activity+1);
            unsigned flags=unsigned(values[2]!=values[3]) |
                 (unsigned(entered!=locked)<<1) | (unsigned(locked!=get(hes_ws_activity+2))<<2) |
                 (unsigned(get(hes_ws_activity+3)!=get(hes_ws_activity+4))<<3) |
                 (unsigned(get(hes_dpu_counts+3)!=flips)<<4) | (unsigned(get(hes_present_counts+5)!=0)<<5);
            for(unsigned i=0;i<4;i++)flags|=unsigned(get(hes_ws_resources+i)!=0)<<(6+i);
            unsigned v[9]{};
            if(sync.sample({unsigned(ns/1000000),hidQueue.generation,get(hes_ws_bsd+1),
                            values[0],values[1],down+up,flips,entered,get(hes_present_counts),
                            get(hes_ws_bsd+2),flags},v)){
                char note[96];
                snprintf(note,sizeof(note),"MARK HIDSYNC %x %x %x %x %x %x %x %x %x",
                         v[0],v[1],v[2],v[3],v[4],v[5],v[6],v[7],v[8]);
                hes_record(note);
                if(v[1]==1 && !v[5] && !v[6] && !v[8])
                    hes_desktop_stall(v[0],v[1],get(hes_ws_bsd));
            }
        }
#endif
        if(!activity.due(down,up))continue;
#ifdef HES_DAILY
        // Only the registry sampler runs this, never the input or display path.
        // A desktop can keep flipping while individual apps stop responding.
        const auto ms=unsigned(ns/1000000);
        if(driver && up!=lastRelease && flips!=lastDisplay && ms-lastProbeMs>=12000 &&
           !__atomic_load_n(&hes_panel_dark,__ATOMIC_ACQUIRE)){
            lastProbeMs=ms;
            hes_desktop_stall(ms,3,0);
        }
        lastRelease=up;
        lastDisplay=flips;
#endif
        unsigned idle,move;
        hes::HidActivity::read(idle,move);
        char note[96];
        snprintf(note,sizeof(note),"MARK HIDACT %x %x %x %x %x %x %x %x",
                 unsigned(ns/1000000),down,up,values[0],flips,idle,move,unsigned(driver));
        hes_record(note);
#endif
    }
}
extern "C" void hes_start_hid_queue_diag(){
    thread_t thread=nullptr;
    if(kernel_thread_start(sampleHidQueue,nullptr,&thread)==KERN_SUCCESS)thread_deallocate(thread);
    else hidQueue.publish(hes::HidQueue::WorkerFailed,0,0,nullptr);
}
#endif
extern "C" void native_touch_set_sink(Touch f,void *p) {touch.set(f,p);}
extern "C" void native_buttons_set_sink(Keys f,void *p) {keys.set(f,p);}
extern "C" bool hes_send_buttons(unsigned mask) {return keys.send(mask&14u);}
// One serialized, thread-context producer. Input is a decoded THP contact set.
extern "C" bool hes_touch_frame(const HesFinger *f,unsigned n) {
    if(!input || !hes::valid(f,n)) return false;
    // Sheng TouchProbe.cpp suppresses idle frames before notifying the HID sink.
    // Commit only after notification so a detached sink cannot swallow tip-up.
    static bool hadContacts=false;
#ifdef HES_DAILY
    // A dark touch is never a wake request. End any previously delivered
    // contact, then wait for a physical lift even if a key lights the panel.
    // Apply before filtering so a pending press cannot leak across wake.
    static hes::DarkTouch darkTouch;
    if(darkTouch.suppress(n!=0,__atomic_load_n(&hes_panel_dark,__ATOMIC_ACQUIRE)))n=0;
#endif
#ifdef HES_GOODIX
    static hes::TouchFilter filter;
    static bool pendingLift=false;
    static uint64_t liftDue=0;
    static unsigned liftSeq=0,liftRetries=0;
    if(!pendingLift && !n && !hadContacts && !filter.noise.had_down && !filter.pending)return true;
    uint64_t now;
    absolutetime_to_nanoseconds(mach_absolute_time(),&now);
    auto liftDone=[](unsigned seq){
        return __atomic_load_n(&acceptedSeq,__ATOMIC_ACQUIRE)==seq ||
               __atomic_load_n(&idleLiftSeq,__ATOMIC_ACQUIRE)==seq;
    };
    if(pendingLift){
        // Preserve the even sequence and empty snapshot. The HID timer may
        // already have completed this release. Never let a reused tip ID
        // supersede the old release before its work-loop acknowledgement.
        if(!liftDone(liftSeq)){
            if(now<liftDue && (!n || liftRetries))return true;
#ifdef HES_TOUCH_DIAG
            hes::countLive(hes::TouchLive::SendBegin);
#endif
            const bool live=touch.send();
#ifdef HES_TOUCH_DIAG
            hes::countLive(hes::TouchLive::SendEnd);
#endif
            if(!liftDone(liftSeq)){
                hes::countTouch(hes::TouchCount::Unacked);
                if(liftRetries<7)++liftRetries;
                liftDue=now+(liftRetries<7?(8000000ull<<liftRetries):1000000000ull);
                return live;
            }
        }
        pendingLift=false;
        filter.commit(nullptr,0,now);
        hadContacts=false;
        if(!n)return true;
    }
    if(!filter.confirm(f,n,now,hadContacts)){
        hes::countTouch(hes::TouchCount::Guarded);
        return true;
    }
    bool accepted=__atomic_load_n(&acceptedSeq,__ATOMIC_ACQUIRE)==
                  __atomic_load_n(&native_touch_seq,__ATOMIC_ACQUIRE);
    bool publish=filter.prepare(f,n,now,accepted);
    static bool noisy=false;
    if(!noisy && filter.noise.drops_flood){
        noisy=true;
        hes_record("MARK THP FILTER FLOOD");
    }
    if(!publish)return true;
#endif
    bool next=hadContacts;
    if(!touch_should_publish(int(n),&next))return true;
    __atomic_add_fetch(&native_touch_seq,1,__ATOMIC_SEQ_CST);
    native_touch_count=n;
    for(unsigned i=0;i<n;i++) {
        native_touch_ids[i]=f[i].id;
        native_touch_xs[i]=f[i].x;
        native_touch_ys[i]=f[i].y;
    }
    __atomic_add_fetch(&native_touch_seq,1,__ATOMIC_RELEASE);
#ifdef HES_INTERACTIVE_CPU
    // Start the first vote before the synchronous HID work-loop handoff.
    // Only a confirmed press that passed the noise gates can wake the worker.
    if(n && !hadContacts && hes_hid_was_paired())hes_cpu_hint(true,0);
#endif
#ifdef HES_GOODIX
    if(n)hes::countTouch(hes::TouchCount::Notify);
#endif
#ifdef HES_TOUCH_DIAG
    hes::countLive(hes::TouchLive::SendBegin);
#endif
    const bool sent=touch.send();
#ifdef HES_TOUCH_DIAG
    hes::countLive(hes::TouchLive::SendEnd);
#endif
#ifdef HES_GOODIX
    // The producer is serialized. A later timer retry may still succeed.
    const unsigned seq=__atomic_load_n(&native_touch_seq,__ATOMIC_ACQUIRE);
    if(!sent || (n?__atomic_load_n(&acceptedSeq,__ATOMIC_ACQUIRE)!=seq:!liftDone(seq))){
        hes::countTouch(hes::TouchCount::Unacked);
        if(!n){
            pendingLift=true;liftSeq=seq;liftRetries=0;liftDue=now+8000000ull;
            return sent;
        }
    }
#endif
    if(!sent)return false;
#ifdef HES_GOODIX
#ifdef HES_TOUCH_DIAG
    // One bounded summary after a completed single-finger hold or drag.
    // No coordinates, raw matrix, or identifiers leave the input thread.
    if(!n && filter.scans && now>=filter.downNs && now-filter.downNs>=750000000ull){
        char line[96];
        const auto last=filter.publishedNs;
        const auto tail=last>=filter.downNs && now>=last ? (now-last)/1000000 : 0;
        const int used=snprintf(line,sizeof line,"MARK THP HOLD %u %u %u %u t%u",
                 unsigned((now-filter.downNs)/1000000),filter.scans,filter.quiet,filter.delivered,
                 unsigned(tail));
        // Same guest clock as DPU DRAG. Count large steps after a pause,
        // including deliberate restarts. Never report individual positions.
        if(used>0 && unsigned(used)+28u<sizeof line)
            snprintf(line+used,sizeof line-unsigned(used)," g%x/%x/%x",
                     filter.smoothed,filter.bursts,unsigned(now/1000000));
        hes_record(line);
    }
#endif
    filter.commit(f,n,now);
#endif
    hadContacts=next;
    return true;
}
extern "C" bool hes_start_input() {
    if(input) return true;
    if(!gate) gate=IOLockAlloc();
    auto parent=IOService::getResourceService();
    if(!gate || !parent) return false;
#ifdef HES_GOODIX
    // Late desktop startup. Prefer the published HID resource without waiting.
    OSDictionary *match=IOService::serviceMatching("IOHIDResource");
    IOService *resource=match ? IOService::copyMatchingService(match) : nullptr;
    OSSafeReleaseNULL(match);
    if(resource) parent=resource;
    hes_record(resource ? "MARK THP PARENT HID" : "MARK THP PARENT FALLBACK");
#endif
#if defined(HES_DAILY) && defined(HES_GOODIX)
    // Report 2 is all the side keys emit. The combined service also
    // advertises an unidentified boot keyboard and starts Keyboard Setup
    // Assistant on every fresh Data volume. Keep the SPI digitizer separate.
    auto s=native_hid_power_key_allocate();
#else
    auto s=native_hid_input_allocate();
#endif
    bool attached=false;
    bool started=s && s->init() && (attached=s->attach(parent)) && s->start(parent);
    if(!started && attached) s->detach(parent);
#ifdef HES_GOODIX
    OSSafeReleaseNULL(resource);
#endif
    if(started) {
        input=s;
        s->registerService();
#if defined(HES_DAILY) && defined(HES_GOODIX)
        hes_record("MARK THP CONSUMER");
#endif
        return true;
    }
    OSSafeReleaseNULL(s);
    return false;
}

// Serialized board startup. Legacy configurations can already have a
// digitizer. Daily Goodix has only the Consumer Control service at this point.
extern "C" IOService *native_hid_touch_allocate();
extern "C" bool hes_start_digitizer(){
    if(!hes_start_input())return false;
    IOLockLock(gate);
    bool bound=touch.fn && touch.ctx;
    IOLockUnlock(gate);
    if(bound)return true;
    static IOService *digitizer;
    if(digitizer)return false;
    auto parent=IOService::getResourceService();
    auto s=native_hid_touch_allocate();
    bool attached=false;
    if(parent && s && s->init() && (attached=s->attach(parent)) && s->start(parent)){
        IOLockLock(gate);
        bound=touch.fn && touch.ctx==s;
        IOLockUnlock(gate);
        if(bound){digitizer=s;s->registerService();return true;}
        s->stop(parent);
    }
    if(attached)s->detach(parent);
    OSSafeReleaseNULL(s);
    return false;
}
