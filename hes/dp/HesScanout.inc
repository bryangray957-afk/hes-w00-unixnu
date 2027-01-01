// SPDX-License-Identifier: BSD-2-Clause-Patent
// Included in HesDpu.cpp. The primary path keeps its VIGs, page tables
// and timing policy. The DP path never writes a DSI, UFS or USB register.
#include "HesHistory.h"
#include "../usb/HesConnectorInfo.h"
#include "HesSchedule.h"
extern "C" bool iceland_dp_lit(void);
extern "C" void hes_dp_latch_failed(void);
namespace hesdp {
using Prepare=int(*)(void *,const iceland_dp_link *,uint64_t *,uint32_t,uint32_t *);
using Notify=void(*)(void *,int);
struct Bus {
    void sleep(unsigned ms) const {IOSleep(ms);}
    uint32_t read(unsigned reg) const {return rd(gDpu.mdss.va,reg);}
    void write(unsigned reg,unsigned v) const {wr(gDpu.mdss.va,reg,v);}
    uint64_t *entries(){
        return ptTable(3u+kSlots*(kSlotBytes>>21));
    }
    void leaf(unsigned idx,uint64_t pa){entries()[idx]=pa?leafEntry(pa):0;}
    bool publish(unsigned first,unsigned n){
        cleanRange(uintptr_t(entries()+first),n*8u);
        return tlbAll();
    }
    bool fault() const {return (rd(gDpu.cb.va,0x58)&kFsrFault)!=0;}
};
struct Head {
    Route route;
    Frames frames;
    Bus bus;
    iceland_dp_link link;
    IOLock *lock=nullptr;
    uint64_t *pages=nullptr;
    void *ctx=nullptr;
    Prepare prepare=nullptr;
    Notify notify=nullptr;
    unsigned ticket=0,registered=0,claimed=0,declined=0;
    History history;
    bool targetHalf=false;
    unsigned frame=0,target=0,calls=0,error=0;
    bool running=false,connected=false,stuck=false;
    void report(unsigned stage){
        if(stage>=11)error=stage;
        char str[128];
        snprintf(str,sizeof str,"MARK DAILY DPDPU %u %u %u %u %u %u %u",
             stage,link.seq,route.width,route.height,route.rate,route.pipes(),calls);
        hes_record(str);
    }
    static unsigned addr(unsigned n){return kExternalBase+Frames::offset(n);}
    bool mapScratch(unsigned count){
        const uint64_t need=uint64_t(route.width)*route.height*4;
        if(count!=(need+4095)/4096 || count>Frames::maxPages)return false;
        return frames.replace(bus,Frames::scratch,need,[&](unsigned i,uint64_t &len){
            len=4096;return pages[i];
        });
    }
    bool complete(){
        if(frames.pending==~0u)return true;
        if(!running || !route.latched(bus,frame,target))return false;
        if(frames.pending<Frames::direct)history.latched(link.seq,targetHalf);
        frames.showing=frames.pending;
        frames.pending=~0u;
        return true;
    }
    uint32_t map(unsigned slot,IOMemoryDescriptor *mem,uint64_t bytes){
        if(slot>=Frames::direct || stuck)return 0;
        if(!mem){
            if(!frames.mapped[slot])return 1;
            if(!running)return 0;
            return frames.replace(bus,slot,0,[](unsigned,uint64_t &){return 0ull;})?1:0;
        }
        if(!running || !bytes || bytes>mem->getLength() || !hes_dp_scanout_ready())return 0;
        const bool ok=frames.replace(bus,slot,bytes,[&](unsigned i,uint64_t &len){
            IOByteCount n=0;
            uint64_t pa=mem->getPhysicalSegment(uint64_t(i)*4096,&n,kIOMemoryMapperNone);
            len=n;
            return pa;
        });
        return ok?addr(slot):0;
    }
    bool flip(unsigned base,unsigned pitch,bool fp16){
        if(!running || !hes_dp_scanout_ready() || !complete() || bus.fault() || !route.active(bus))
            return false;
        unsigned slot=Frames::scratch;
        if(!base){
            pitch=route.width*4;
            base=addr(slot);
            fp16=false;
        }else{
            if(base<kExternalBase)return false;
            slot=(base-kExternalBase)/Frames::plane;
            if(slot>=Frames::direct || base!=addr(slot))return false;
        }
        if(!frames.valid(slot,route.width,route.height,pitch,fp16))return false;
        if(frames.showing>Frames::scratch || !route.current(bus,addr(frames.showing)))return false;
        // The IOMFB gate defers a split flip across the wrap window on
        // its timer. This path must never busy-wait for the next vblank.
        frame=bus.read(Route::frame);target=base;targetHalf=fp16;
        route.flip(bus,base,pitch,fp16);
        frames.pending=slot;
        if(!calls++)report(fp16?4:3);
        return true;
    }
    bool stillUp(){
        iceland_dp_link latest{};
        return hes_dp_scanout_ready() && iceland_dp_get_link(&latest) &&
               latest.up && latest.seq==link.seq && latest.hpd;
    }
    bool stop(){
        // Drop the timing engine before telling IOMFB to retire any
        // descriptors, including the previously displayed direct slot.
        IOLockLock(lock);
        const bool wasOn=running;
        running=false;
        IOLockUnlock(lock);
        if(wasOn){
            for(unsigned n=0;n<50 && bus.read(Route::flush);n++)IOSleep(1);
            iceland_dp_stream(false);
            bus.write(Route::out,0);
            // DP video mode may finish the in-flight scan at the following
            // vblank. Observe a stable counter for at least a full period.
            const unsigned wait=1000000/route.rate+3;
            bool stopped=false;
            for(unsigned i=0;i<3;i++){
                const auto first=bus.read(Route::frame);
                IOSleep(wait);
                if(!bus.read(Route::out) && !(bus.read(Route::status)&1) &&
                   !bus.read(Route::flush) && bus.read(Route::frame)==first){
                    stopped=true;break;
                }
            }
            if(!stopped){stuck=true;report(91);return false;}
            if(!route.restore(bus)){stuck=true;report(93);return false;}
        }else{
            route.used=0;
            if(!route.release(bus)){stuck=true;report(93);return false;}
        }
        IOLockLock(lock);
        frames.showing=frames.pending=~0u;
        for(unsigned i=0;i<=Frames::scratch;i++)if(frames.mapped[i]){
            if(!frames.replace(bus,i,0,[](unsigned,uint64_t &){return 0ull;}))stuck=true;
        }
        IOLockUnlock(lock);
        if(stuck || frames.failed){stuck=true;report(92);return false;}
        __atomic_store_n(&claimed,0u,__ATOMIC_RELEASE);
        if(connected){connected=false;notify(ctx,0);}
        if(wasOn)report(0);
        return true;
    }
    bool begin(){
        __atomic_store_n(&claimed,1u,__ATOMIC_SEQ_CST);
        if(!stillUp() || !link.n_modes || link.n_modes>ICELAND_DP_MODES || link.chosen>=link.n_modes ||
           bus.fault() || !route.prepare(bus,link.modes[link.chosen],link.wide_bus,addr(Frames::scratch))){
            report(11);return false;
        }
        uint32_t count=0;
        if(prepare(ctx,&link,pages,Frames::maxPages,&count) || !stillUp()){
            report(12);return false;
        }
        if(!mapScratch(count) || !stillUp() || !route.available(bus)){report(13);return false;}
        const unsigned first=bus.read(Route::frame);
        calls=0;
        route.start(bus);
        // No IOMFB swaps are accepted before this head has been plugged.
        IOLockLock(lock);
        frames.showing=Frames::scratch;running=true;
        IOLockUnlock(lock);
        iceland_dp_stream(true);
        if(!iceland_dp_lit()){report(15);return false;}
        for(unsigned ms=0;ms<125;ms++){
            if(!stillUp() || bus.fault())break;
            if(route.active(bus) && route.latched(bus,first,addr(Frames::scratch))){
                IOLockLock(lock);
                history.attached(link);
                IOLockUnlock(lock);
                connected=true;
                notify(ctx,1);report(1);
                return true;
            }
            IOSleep(1);
        }
        report(14);return false;
    }
    void process(){
        if(stuck)return;
        iceland_dp_link next{};
        bool up=hes_dp_scanout_ready() && iceland_dp_get_link(&next) && next.up && next.hpd;
        if(running && (!up || next.seq!=link.seq)){
            if(!stop())return;
        }
        if(!up || running || declined==next.seq)return;
        link=next;
        error=0;
        if(!begin()){
            declined=link.seq;
            const bool failed=stillUp();
            if(!stop())stuck=true;
            IOLockLock(lock);
            history.fail(error?error:10);
            IOLockUnlock(lock);
            if(failed && !stuck)hes_dp_latch_failed();
        }
    }
};
static Head head;
static void run(void *,wait_result_t){
    for(;;){
        const unsigned n=__atomic_load_n(&head.ticket,__ATOMIC_ACQUIRE);
        if(__atomic_load_n(&head.registered,__ATOMIC_ACQUIRE)==2)head.process();
        if(n!=__atomic_load_n(&head.ticket,__ATOMIC_ACQUIRE))continue;
        if(assert_wait(event_t(&head.ticket),THREAD_UNINT)!=THREAD_WAITING)continue;
        if(n!=__atomic_load_n(&head.ticket,__ATOMIC_ACQUIRE))
            (void)clear_wait(current_thread(),THREAD_AWAKENED);
        else (void)thread_block(THREAD_CONTINUE_NULL);
    }
}
}
extern "C" void hes_dp_scanout_signal(){
    __atomic_add_fetch(&hesdp::head.ticket,1u,__ATOMIC_RELEASE);
    thread_wakeup(event_t(&hesdp::head.ticket));
}
extern "C" bool hes_dp_scanout_ready(){
    return __atomic_load_n(&hesdp::head.registered,__ATOMIC_ACQUIRE)==2 &&
           __atomic_load_n(&gDpu.live,__ATOMIC_SEQ_CST);
}
extern "C" bool hes_dp_scanout_busy(){
    return __atomic_load_n(&hesdp::head.claimed,__ATOMIC_SEQ_CST)!=0;
}
extern "C" uint32_t iceland_dpout_max_width(){return 3840;}
extern "C" int iceland_dpout_register(void *ctx,hesdp::Prepare prepare,hesdp::Notify notify){
    auto &o=hesdp::head;
    unsigned wanted=0;
    if(!ctx || !prepare || !notify ||
       !__atomic_compare_exchange_n(&o.registered,&wanted,1u,false,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE))return -1;
    const unsigned bytes=hesdp::Frames::maxPages*sizeof(uint64_t);
    o.pages=static_cast<uint64_t *>(IOMalloc(bytes));
    o.lock=IOLockAlloc();
    o.ctx=ctx;o.prepare=prepare;o.notify=notify;
    thread_t th=nullptr;
    if(!o.pages || !o.lock || kernel_thread_start(hesdp::run,nullptr,&th)!=KERN_SUCCESS || !th){
        if(o.pages)IOFree(o.pages,bytes);
        if(o.lock)IOLockFree(o.lock);
        o.pages=nullptr;o.lock=nullptr;
        o.ctx=nullptr;o.prepare=nullptr;o.notify=nullptr;
        __atomic_store_n(&o.registered,0u,__ATOMIC_RELEASE);
        return -1;
    }
    thread_deallocate(th);
    __atomic_store_n(&o.registered,2u,__ATOMIC_RELEASE);
    hes_dp_scanout_signal();
    return 0;
}
extern "C" int iceland_dpout_set_mode(unsigned index){return iceland_dp_set_mode(index);}
extern "C" unsigned iceland_dpout_direct_map(unsigned slot,IOMemoryDescriptor *memory,uint64_t bytes){
    auto &o=hesdp::head;
    if(!o.lock)return 0;
    IOLockLock(o.lock);
    const auto result=o.map(slot,memory,bytes);
    IOLockUnlock(o.lock);
    return result;
}
extern "C" unsigned hes_dp_schedule(bool pending){
    auto &o=hesdp::head;
    if(!o.lock)return pending?500u:0u;
    unsigned hint=pending?500u:0u;
    IOLockLock(o.lock);
    if(o.running && hes_dp_scanout_ready() && (pending || o.route.wide)){
        const unsigned line=o.bus.read(hesdp::Route::line);
        const unsigned vt=o.route.total,mhz=o.route.rate;
        hint=pending?hesdp::nextCheck(vt,mhz,line,o.bus.read(hesdp::Route::frame)!=o.frame):
                     hesdp::splitWait(vt,mhz,line);
    }
    IOLockUnlock(o.lock);
    return hint;
}
extern "C" bool hes_dp_direct_flip(unsigned base,unsigned stride,bool fp16){
    auto &o=hesdp::head;
    if(!o.lock)return false;
    IOLockLock(o.lock);
    const auto result=o.flip(base,stride,fp16);
    IOLockUnlock(o.lock);
    return result;
}
extern "C" bool iceland_dpout_direct_flip(unsigned base,unsigned stride){
    return hes_dp_direct_flip(base,stride,false);
}
extern "C" bool iceland_dpout_flushed(){
    auto &o=hesdp::head;
    if(!o.lock)return false;
    IOLockLock(o.lock);
    const bool done=o.complete();
    IOLockUnlock(o.lock);
    return done;
}

// The service worker never takes the display lock away from a pending
// flip. Return only the mode confirmed by scanning the initial surface.
// A separately latched desktop frame is stronger evidence than training.
extern "C" bool hes_live_scanout(HesConnectorInfo *out){
    auto &o=hesdp::head;
    if(__atomic_load_n(&o.registered,__ATOMIC_ACQUIRE)!=2 || !hes_dp_scanout_ready())return true;
    if(!IOLockTryLock(o.lock))return false;
    const auto &h=o.history;
    if(o.running && h.seq && h.seq==o.link.seq && !h.error){
        out->width=h.width;
        out->height=h.height;
        out->millihertz=h.mhz;
        out->lanes=h.lanes;
        out->latched=h.frames!=0;
    }
    IOLockUnlock(o.lock);
    return true;
}
extern "C" void hes_dp_report(){
    auto &o=hesdp::head;
    if(__atomic_load_n(&o.registered,__ATOMIC_ACQUIRE)!=2 || hes_dp_scanout_busy())return;
    IOLockLock(o.lock);
    const auto info=o.history;
    IOLockUnlock(o.lock);
    if(!info.ready())return;
    char str[128];
    snprintf(str,sizeof(str),"MARK DAILY DPHIST %u %u %u %u %u %u %u %u %u",
        info.seq,info.width,info.height,info.mhz,info.lanes,info.khz,info.frames,info.format,info.error);
    hes_record(str);
}
