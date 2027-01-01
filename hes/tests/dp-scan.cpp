// SPDX-License-Identifier: BSD-2-Clause-Patent
// Connect the real HES scanout worker to the C transmitter under test.
// The lock and IOMFB page callbacks are synchronous. Wake the worker
// only after the link mutex is dropped, as with the real release wait.
#include "HesRoute.h"
#include "HesFrames.h"
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
using R=hesdp::Route;
using F=hesdp::Frames;
using IOByteCount=uint64_t;
using IOLock=unsigned;
using wait_result_t=int;
using thread_t=void*;
using event_t=void*;
constexpr unsigned kSlots=6,kSlotBytes=32u<<20,kExternalBase=0x8c000000;
constexpr unsigned kIOMemoryMapperNone=0,kFsrFault=0x400001fe;
constexpr int THREAD_UNINT=0,THREAD_WAITING=1,THREAD_AWAKENED=2,THREAD_CONTINUE_NULL=0,KERN_SUCCESS=0;
static struct {
    struct {uintptr_t va;} mdss,cb;
    bool live;
} gDpu={{1},{2},true};
static struct {
    std::map<unsigned,unsigned> regs;
    uint64_t pte[F::bytes/4096]{};
    unsigned locked=0,plugs=0,unplugs=0,seq=0,delays=0,syncs=0;
    bool connected=false,dispatching=false,wedged=false;
} fake;
struct IOMemoryDescriptor {
    uint64_t bytes,pa;
    uint64_t getLength() const{return bytes;}
    uint64_t getPhysicalSegment(uint64_t off,uint64_t *len,unsigned mapper)const{
        assert(off<bytes && !(off&4095) && mapper==kIOMemoryMapperNone);
        *len=bytes-off<16384?bytes-off:16384;
        return pa+2*off;
    }
};
static void *IOMalloc(size_t bytes){return std::calloc(1,bytes);}
static void IOFree(void *p,size_t){std::free(p);}
static IOLock *IOLockAlloc(){return &fake.locked;}
static void IOLockFree(IOLock *){}
static void IOLockLock(IOLock *p){assert(!*p);*p=1;}
static bool IOLockTryLock(IOLock *p){if(*p)return false;IOLockLock(p);return true;}
static void IOLockUnlock(IOLock *p){assert(*p);*p=0;}
static int kernel_thread_start(void(*)(void*,int),void*,void**th){*th=&fake;return 0;}
static void thread_deallocate(void*){}
static void thread_wakeup(event_t){}
static void *current_thread(){return nullptr;}
static int assert_wait(event_t,int){std::abort();}
static int clear_wait(void*,int){std::abort();}
static int thread_block(int){std::abort();}
static unsigned rd(uintptr_t base,unsigned off){
    if(base==2){assert(off==0x58);return 0;}
    assert(base==1 && off<0x1c9000 && !(off&3));
    return fake.regs[off];
}
static void wr(uintptr_t base,unsigned off,unsigned value){
    assert(base==1 && !(off&3));
    assert((off>=R::ctl && off<R::ctl+4096) || (off>=R::out && off<R::out+0x270) ||
           (off>=R::dma(0) && off<R::rec(1)+0x80) || (off>=R::lm(0) && off<R::lm(1)+0x240) ||
           off==R::merge || off==R::merge+4);
    if(off==R::ctl+0x1c && value){
        assert(!fake.regs[R::out]);
        fake.regs[R::flush]=0;
        return;
    }
    fake.regs[off]=value;
}
static void vblank(){
    auto &r=fake.regs;
    if(!r[R::out] || fake.wedged)return;
    ++r[R::frame];
    r[R::flush]=0;
    r[R::line]=100;
    for(unsigned i=0;i<2;i++)r[R::rec(i)+0x64]=r[R::rec(i)+0x4c];
}
static uint64_t *ptTable(unsigned i){
    assert(i==3+kSlots*(kSlotBytes>>21));
    return fake.pte;
}
static uint64_t leafEntry(uint64_t pa){return pa|3;}
static void cleanRange(uintptr_t p,unsigned n){
    assert(p>=uintptr_t(fake.pte) && p+n<=uintptr_t(fake.pte+F::bytes/4096));
}
static bool tlbAll(){fake.syncs++;return true;}

extern "C" void hes_record(const char*);
extern "C" void IOSleep(unsigned);
#define iceland_dpout_max_width sim_max_width
#define hes_dp_scanout_busy sim_busy
#define hes_dp_scanout_ready sim_ready
#define hes_dp_scanout_signal sim_signal
extern "C" bool sim_ready();
extern "C" bool sim_busy();
extern "C" void sim_signal();
#include "HesScanout.inc"
extern "C" unsigned hes_dp_copy_edid(uint32_t,uint8_t*,unsigned);
static int prep(void *ctx,const iceland_dp_link *l,uint64_t *out,unsigned max,unsigned *count){
    assert(ctx==&fake && !fake.connected && !fake.locked && l->up && l->chosen<l->n_modes);
    const auto &m=l->modes[l->chosen];
    uint8_t edid[512];
    assert(hes_dp_copy_edid(l->seq,edid,sizeof edid)>=128);
    *count=(m.hdisplay*m.vdisplay*4+4095)/4096;
    assert(*count<=max);
    for(unsigned i=0;i<*count;i++)out[i]=0x820000000ull+i*4096;
    fake.seq=l->seq;
    return 0;
}
static void notify(void *ctx,int on){
    assert(ctx==&fake && fake.connected!=bool(on) && !fake.locked);
    if(on){
        assert(iceland_dp_lit() && fake.regs[R::out] && !fake.regs[R::flush]);
        ++fake.plugs;
    }else{
        assert(!iceland_dp_lit() && !fake.regs[R::out] && !fake.regs[R::flush]);
        for(auto x:fake.pte)assert(!x);
        ++fake.unplugs;
    }
    fake.connected=on;
}
extern "C" void sim_process(){
    if(fake.dispatching){vblank();return;}
    fake.dispatching=true;
    hesdp::head.process();
    fake.dispatching=false;
}
extern "C" void sim_begin(){
    hesdp::Producer p{};
    const auto page=[](uint64_t off,uint64_t &n){n=16384;return 0x900000000ull+off*2;};
    p.capture(1<<24,page);
    assert(p.valid() && p.first==0x900000000ull && p.middle==0x901000000ull && p.last==0x901ffe000ull);
    p.capture(1<<24,[](uint64_t off,uint64_t &n){
        n=off?1:16384;return 0x900000000ull+off;
    });
    assert(!p.valid() && !p.first && !p.last);
    p.capture(16385,page);assert(!p.valid());
    assert(hesdp::nextCheck(2250,60000,1080,false)==1000);
    assert(hesdp::nextCheck(2250,60000,2100,false)==200);
    assert(hesdp::nextCheck(2250,60000,2230,false)==60);
    assert(hesdp::nextCheck(2250,60000,2300,false)==500);
    assert(hesdp::nextCheck(2250,60000,12,true)==60);
    auto &r=fake.regs;
    r[0x200f4]=2;r[0x20130]=3;r[0x200fc]=r[0x2012c]=0x30000;
    r[R::out+0x25c]=0x10f;
    assert(!iceland_dpout_register(&fake,prep,notify));
    assert(iceland_dpout_register(&fake,prep,notify)<0);
}
extern "C" void sim_frames(unsigned width,unsigned height){
    sim_process();
    auto &h=hesdp::head;
    assert(sim_ready() && sim_busy() && fake.connected && h.running && h.connected);
    assert(h.route.width==width && h.route.height==height && h.history.seq==fake.seq);
    HesConnectorInfo snapshot{};
    IOLockLock(h.lock);
    assert(!hes_live_scanout(&snapshot) && !snapshot.width && fake.locked);
    IOLockUnlock(h.lock);
    assert(hes_live_scanout(&snapshot) && snapshot.width==width && snapshot.height==height);
    assert(snapshot.lanes==h.link.lanes && snapshot.millihertz==h.route.rate && !snapshot.latched);
    for(unsigned i=0;i<4;i++){
        bool fp16=bool(i&1);
        unsigned pitch=width*(fp16?8:4);
        IOMemoryDescriptor mem{uint64_t(pitch)*height,0x900000000ull+i*0x10000000ull};
        uint32_t addr=iceland_dpout_direct_map(i,&mem,mem.bytes);
        assert(addr==kExternalBase+F::offset(i));
        assert(!hes_dp_direct_flip(addr,pitch-16,fp16));
        fake.regs[R::line]=h.route.total-5;
        const unsigned hint=hes_dp_schedule(false);
        if(h.route.wide)assert(hint>0 && hint<=1920);else assert(!hint);
        fake.regs[R::line]=100;
        assert(!hes_dp_schedule(false));
        assert(hes_dp_direct_flip(addr,pitch,fp16) && hes_dp_schedule(true)==1000);
        assert(!iceland_dpout_flushed());
        assert(!iceland_dpout_direct_map(i,nullptr,0));
        assert(!hes_dp_direct_flip(addr,pitch,fp16));
        vblank();
        assert(iceland_dpout_flushed() && h.history.frames==i+1);
        assert(hes_live_scanout(&snapshot) && snapshot.latched && !fake.locked);
        assert(!iceland_dpout_direct_map(i,nullptr,0));
        assert(h.frames.showing==i && h.history.format==(i?3u:1u));
    }
    assert(hes_dp_direct_flip(0,0,false));
    vblank();
    assert(iceland_dpout_flushed() && h.history.frames==4);
    assert(iceland_dpout_direct_map(3,nullptr,0));
    assert(!hes_dp_direct_flip(kExternalBase+F::offset(3),width*8,true));
}
extern "C" void sim_end(){
    sim_process();
    assert(!fake.connected && !sim_busy() && !hesdp::head.stuck && !fake.locked);
    assert(fake.plugs && fake.plugs==fake.unplugs && !fake.regs[R::dma(0)] && !fake.regs[R::dma(1)]);
    HesConnectorInfo gone{};
    assert(hes_live_scanout(&gone) && !gone.width && !gone.height && !gone.latched);
    hes_dp_report();
}
extern "C" void sim_wedge(){
    assert(sim_busy() && fake.connected);
    fake.wedged=true;
    fake.regs[R::flush]=hesdp::head.route.dataBits();
}
extern "C" void sim_quarantined(){
    assert(sim_busy() && fake.connected && hesdp::head.stuck && hesdp::head.route.held);
    assert(fake.pte[F::offset(F::scratch)/4096] && fake.plugs==fake.unplugs+1);
}
