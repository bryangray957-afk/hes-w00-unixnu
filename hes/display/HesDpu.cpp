// SPDX-License-Identifier: BSD-2-Clause-Patent
// HES port of iceland/package/IcelandDpuDirect.cpp. Permanent panel and a separate hot-pluggable DP head.
// Ported cleanly from mzakamin-hub/UniXNU-iceland (bsd/dev/hakios_iceland_dpu.c) for IOKit linking.
#include <IOKit/IOBufferMemoryDescriptor.h>
#include <IOKit/IODeviceMemory.h>
#include <IOKit/IOLib.h>
#include <kern/task.h>
#ifdef HES_TABLET_UI
extern "C" uint64_t hes_press_tick;
#endif
#if defined(HES_PANEL) || defined(HES_TABLET_UI)
#include <kern/clock.h>
#endif
#include <kern/thread.h>
#include <pexpert/pexpert.h>
#include <stdint.h>
#include <string.h>

#include "HesDpuPolicy.h"
#ifdef HES_DP
#include <kern/sched_prim.h>
#include <IOKit/IOLocks.h>
#include "../dp/HesFrames.h"
#include "../dp/HesRoute.h"
extern "C" bool hes_dp_scanout_busy();
extern "C" bool hes_dp_scanout_ready();
extern "C" void hes_dp_scanout_signal();
#endif
#ifdef HES_DAILY
#include "../package/HesDaily.h"
#include "../daily/HesPanel.h"
#ifdef HES_DFPS
#include "HesRateControl.h"
extern "C" int hes_compositor_hz;
#endif
static_assert(HesMaxLevel==hes::lastStep,"HES brightness levels");
#include "../package/HesPon.h"
#include <IOKit/IOWorkLoop.h>
#include <IOKit/IOTimerEventSource.h>
#include <mach/mach_time.h>
extern "C" bool hes_send_buttons(unsigned);
extern "C" unsigned hes_hid_was_paired();
extern "C" { unsigned hes_panel_dark; }
#ifdef HES_BLANK_PACE
extern "C" { unsigned hes_panel_blanked; }
#endif
extern "C" void hes_daily_start();
extern "C" int hes_try_spmi();
extern "C" void hes_leave_spmi();

#endif
#ifdef HES_GUARDED_SCANOUT
#if !defined(HES_EDGE_PRESENT) || !defined(HES_CPU_SCANOUT) || defined(HES_PANEL)
#error "Protected FP16 needs the private fallback and HD224 edge checks"
#endif
extern "C" unsigned hes_scanout_claim(unsigned,const uint64_t *,unsigned,void *,uint32_t *);
extern "C" void hes_scanout_release(unsigned);
extern "C" bool hes_scanout_requested(unsigned);
extern "C" bool hes_scanout_no_writer();
#endif
#ifdef HES_PANEL_CADENCE
#include "HesDpuCadence.h"
#endif
#ifdef HES_INTF_120
#if !defined(HES_HD224_120) || !defined(HES_PANEL_CADENCE) || !defined(HES_FAST_PRESENT)
#error "HD224 INTF1 experiment requires measured TE and the private CPU presenter"
#endif
#endif
#if defined(HES_INTF_120) || defined(HES_EDGE_PRESENT)
#include "HesAutoRefresh.h"
#endif
#ifdef HES_IDLE_REFRESH
#include "HesIdleRefresh.h"
#endif
// FE reads these independently. The USB worker never accesses display MMIO.
extern "C" { unsigned hes_dpu_counts[7]; }
extern "C" void hes_record(const char *);
extern "C" uintptr_t hes_panic_bgra;
extern "C" volatile unsigned hes_ws_submit_ok,hes_ws_submit_fail;
extern "C" unsigned hes_diag_contacts,hes_diag_touch[5];
#ifdef HES_IDLE_REFRESH
extern "C" void hes_display_quiet(bool);
#endif
extern "C" bool native_adreno_both_rings_fences(unsigned*,unsigned*,unsigned*,unsigned*);
namespace {
using namespace hesdpu;
enum DpuCount : unsigned { SyncCalls, Edges, Software, Programs, Latches, BootReturns, Lost };
static void countDpu(DpuCount index){
    __atomic_add_fetch(&hes_dpu_counts[index],1u,__ATOMIC_RELAXED);
}
constexpr uint64_t kMdssPa=0x9800000;
constexpr uint32_t kMdssSize=0x1c9000;
constexpr uint64_t kSmmuPa     = 0x15000000ULL;
constexpr uint32_t kDisplaySid = 0x800u;
constexpr uint32_t kFsrFault   = 0x1feu | (1u << 30) | (1u << 31);
constexpr uint32_t kSctlrOn    = (1u << 12) | (1u << 5) | (1u << 2) | (1u << 1) | (1u << 0);
constexpr uint32_t kTcr32Bit   = (1u << 23) | (3u << 12) | (1u << 10) | (1u << 8) | 32u;

constexpr uint32_t kTcr2_40Bit = 2u | (7u << 15);
constexpr uint32_t kMair0      = 0x44u | (0xffu << 8) | (0x04u << 16) | (0xf4u << 24);
constexpr uint32_t kAsid       = 0x2du;
constexpr uint32_t kSlotBase   = 0x80000000u;
constexpr uint32_t kSlotBytes  = 32u << 20;
// 0/1 stay private. 2..4 cache three WindowServer mappings. Only the GPU
// presenter can allocate the last private slot.
#ifdef HES_GUARDED_SCANOUT
constexpr uint32_t kBorrowEnd  = 5u;
#ifdef HES_GPU_PRESENT
constexpr uint32_t kSlots      = kBorrowEnd+1;
#else
constexpr uint32_t kSlots      = kBorrowEnd;
#endif
#else
constexpr uint32_t kSlots      = 4u;
#endif
#ifdef HES_DP
constexpr unsigned kExternalL3=hesdp::Frames::bytes>>21;
constexpr unsigned kExternalBase=kSlotBase+kSlots*kSlotBytes;
static_assert(kExternalBase+hesdp::Frames::bytes<=0xc0000000u);
#else
constexpr unsigned kExternalL3=0;
#endif
static_assert(kSlots*kSlotBytes <= 1u<<30);

inline uint64_t leafEntry(uint64_t pa) {
    return (pa & 0xfffffffff000ULL) | 3ULL | (1ULL << 10) | (2ULL << 8) | (3ULL << 6) | (1ULL << 11) | (3ULL << 53);
}

struct MapWin { IOMemoryMap *map = nullptr; uintptr_t va = 0; };

bool mapMmio(MapWin &w, uint64_t pa, uint64_t sz) {
    IODeviceMemory *m = IODeviceMemory::withRange(pa, sz);
    w.map = m ? m->map(kIOMapAnywhere | kIOMapInhibitCache) : nullptr;
    if (m) m->release();
    w.va = w.map ? static_cast<uintptr_t>(w.map->getVirtualAddress()) : 0;
    return w.va != 0;
}

inline uint32_t rd(uintptr_t b, uint32_t o) {
    uint32_t v = *reinterpret_cast<volatile uint32_t *>(b + o);
    __asm__ volatile("dsb ld" ::: "memory");
    return v;
}
inline void wr(uintptr_t b, uint32_t o, uint32_t v) {
    *reinterpret_cast<volatile uint32_t *>(b + o) = v;
    __asm__ volatile("dsb sy" ::: "memory");
}

void cleanRange(uintptr_t va, size_t size) {
    for (uintptr_t l = va & ~63ULL; l < va + size; l += 64u) {
        __asm__ volatile("dc civac, %0" :: "r"(l) : "memory");
    }
    __asm__ volatile("dsb sy" ::: "memory");
}

struct DpuState {
    MapWin mdss, gr0, gr1, cb, cb0;
    IOBufferMemoryDescriptor *ptBuf = nullptr;
    uintptr_t ptVa = 0;
    uint64_t ptPa = 0;
    uint32_t bank = 0, panel = 0, stride = 0, height = 0, flushMask = 0;
    uint32_t panelL3 = 0;
    bool live = false, va64 = false, tried = false;
    uint32_t found[8] = {};

} gDpu;

static void disableDpu(){
    if(gDpu.live)countDpu(Lost);
    __atomic_store_n(&gDpu.live,false,__ATOMIC_RELEASE);
#ifdef HES_DP
    hes_dp_scanout_signal();
#endif
}

inline uint64_t *ptTable(uint32_t n) {
    return reinterpret_cast<uint64_t *>(gDpu.ptVa + (uintptr_t)n * 0x1000u);
}
inline uint64_t ptTablePa(uint32_t n) {
    return gDpu.ptPa + (uint64_t)n * 0x1000ULL;
}

bool tlbAll() {
#ifdef HES_DP
    // Both display heads share the original display context. Keep each
    // full invalidate paired with its sync. No sleeps or callback here.
    static unsigned flushing;
    unsigned tries=0;
    while(__atomic_exchange_n(&flushing,1u,__ATOMIC_ACQUIRE)){
        if(++tries>1200)return false;
        IODelay(10);
    }
#endif
    wr(gDpu.cb.va, 0x618u, 0u);
    wr(gDpu.cb.va, 0x7f0u, 0u);
    for (int i = 0; i < 1000 && (rd(gDpu.cb.va, 0x7f4u) & 1u); ++i) IODelay(10);
    const bool done=!(rd(gDpu.cb.va,0x7f4u)&1u);
#ifdef HES_DP
    __atomic_store_n(&flushing,0u,__ATOMIC_RELEASE);
#endif
    return done;
}

void bankBack() {
#ifdef HES_DP
    // Never reselect identity while INTF0 could still fetch an IOVA.
    if(hes_dp_scanout_busy())return;
#endif
    wr(gDpu.cb.va, 0x0u, gDpu.found[6]);
    tlbAll();
    wr(gDpu.cb.va, 0x58u, rd(gDpu.cb.va, 0x58u));
    wr(gDpu.cb.va, 0x20u, gDpu.found[1]);
    wr(gDpu.cb.va, 0x24u, gDpu.found[2]);
    wr(gDpu.cb.va, 0x30u, gDpu.found[3]);
    wr(gDpu.cb.va, 0x38u, gDpu.found[4]);
    wr(gDpu.cb.va, 0x3cu, gDpu.found[5]);
    if (gDpu.va64) wr(gDpu.cb.va, 0x10u, gDpu.found[0]);
}

static unsigned counter,front=Panel,pipeMask,te;
static Edge edge;
static unsigned frame(){return counter?rd(gDpu.mdss.va,counter):~0u;}
static void log3(const char *tag,unsigned a,unsigned b,unsigned c){
    char line[96];
    snprintf(line,sizeof line,"MARK DPU %s %x %x %x",tag,a,b,c);
    hes_record(line);
}
static Source boot[4];
static bool allowHalf,wide;
static Source readSource(uintptr_t r){
    return {rd(r,0),rd(r,4),rd(r,0x5c),rd(r,8)};
}
static Source wanted(unsigned i,bool half){
    if(!half)return boot[i];
    return {HalfFormat,HalfUnpack,HalfStride,boot[i].op};
}
static bool probe(){
    if(!mapMmio(gDpu.mdss,kMdssPa,kMdssSize))return false;
    const auto base=gDpu.mdss.va;
    // Stock HD224 display0 is INTF1. INTF2 is not a second panel.
    {
        constexpr auto off=Dsi[0];
        const unsigned t0=rd(base,off+0x214);
        const auto a=rd(base,off+0xac);
        IOSleep(25);
        const auto b=rd(base,off+0xac);
        const unsigned t1=rd(base,off+0x214);
        IOSleep(25);
        const auto c=rd(base,off+0xac);
        const unsigned t2=rd(base,off+0x214);
        log3("DSI",off,b-a,c-b);
        log3("TE",t1-t0,t2-t1,rd(base,off+0x284));
        if(t0!=~0u && t1!=~0u && t2!=~0u && t1!=t0 && t2!=t1 &&
           t1-t0<0x80000000u && t2-t1<0x80000000u)te=off+0x214;
        // A quiet command-mode panel can repeat a frame over a 25 ms sample.
        // Require two real increments, never substitute the TE timer for a latch.
        unsigned edges=unsigned(advances(a,b))+unsigned(advances(b,c));
        bool valid=(a==b || advances(a,b)) && (b==c || advances(b,c));
        unsigned prev=c;
        if(valid && edges==1 && te){
            for(unsigned n=0;n<4 && edges<2;n++){
                IOSleep(16);
                const auto cur=rd(base,off+0xac);
                if(cur==prev)continue;
                if(!advances(prev,cur)){valid=false;break;}
                ++edges;
                prev=cur;
            }
            log3("RECHECK",edges,c,prev);
        }
        if(valid && edges==2)counter=off+0xac;
    }
    Pipe p[4]={};
    for(unsigned i=0;i<4;i++){
        auto r=base+Vig[i];
        p[i]={rd(r,0x4c),rd(r,0x5c),rd(r,0x14),rd(r,0x18)};
        log3("VIG",i|(p[i].address==Panel?16u:0u)|((p[i].stride&65535)<<8),p[i].size,p[i].xy);
        if(p[i].address==Panel){
            pipeMask|=1u<<i;
            boot[i]=readSource(r);
            log3("SOURCE",i,boot[i].format,boot[i].unpack);
            log3("MODE",i,boot[i].pitch,boot[i].op);
            if(!linearBoot(boot[i]))allowHalf=false;
        }
    }
    gDpu.flushMask=layout(p,Panel);
    log3("PROFILE",counter,pipeMask,gDpu.flushMask);
    return counter && gDpu.flushMask && rd(base,Flush)==0;
}
static bool owns(unsigned expected,bool half=false){
    const auto base=gDpu.mdss.va;
    Pipe p[4]={};
    for(unsigned i=0;i<4;i++){
        auto r=base+Vig[i];
        p[i]={rd(r,0x4c),rd(r,0x5c),rd(r,0x14),rd(r,0x18)};
        if(pipeMask&(1u<<i)){
            const Source cur=readSource(r),ref=wanted(i,half);
            if(cur.format!=ref.format || cur.unpack!=ref.unpack || cur.pitch!=ref.pitch ||
               cur.op!=ref.op)return false;
        }
    }
    return gDpu.flushMask && layout(p,expected,half?HalfStride:Stride)==gDpu.flushMask;
}
static bool setup(){
    auto &d=gDpu;
    d.panel=Panel;d.height=H;d.stride=Stride;
    log3("SETUP",kDisplaySid,pipeMask,d.flushMask);
    if(!mapMmio(d.gr0,kSmmuPa,4096))return false;
    const unsigned stride=Stride,height=H;
    const uint32_t id0 = rd(gDpu.gr0.va, 0x20u);
    const uint32_t id1 = rd(gDpu.gr0.va, 0x24u);
    const uint32_t nsmr = id0 & 0xffu;
    const uint32_t ncb = id1 & 0xffu;
    const uint32_t page = (id1 & (1u << 31)) ? 0x10000u : 0x1000u;
    const uint32_t numpage = 1u << (((id1 >> 28) & 7u) + 1u);

    log3("SMMU",id0,id1,nsmr);
    if(!nsmr || nsmr>128 || !ncb || id0==~0u || id1==~0u)return false;
    uint32_t smrN = ~0u, s2cr = 0;
    for (uint32_t i = 0; i < nsmr && i < 128u; ++i) {
        const uint32_t smr = rd(gDpu.gr0.va, 0x800u + 4u * i);
        if ((smr >> 31) && (((kDisplaySid ^ smr) & ~(smr >> 16) & 0x7fffu) == 0u)) {
            if (smrN != ~0u) {
                IOLog("HES DPU: REFUSED: multiple SMRs (%u, %u)\n", smrN, i);
                return false;
            }
            log3("SMR",i,smr,rd(d.gr0.va,0xc00+4*i));
            if(((smr>>16)&0x7fffu)&~2u)return false;
            smrN = i;
            s2cr = rd(gDpu.gr0.va, 0xc00u + 4u * i);
        }
    }
    if (smrN == ~0u || ((s2cr >> 16) & 3u) != 0u || (s2cr & 0xffu) >= ncb) {
        IOLog("HES DPU: REFUSED: no display route (SMR=%d S2CR=%08x)\n", (int)smrN, s2cr);
        return false;
    }
    gDpu.bank = s2cr & 0xffu;
    log3("ROUTE",smrN,gDpu.bank,page);
    for(unsigned i=0;i<nsmr;i++){
        if(i==smrN || !(rd(d.gr0.va,0x800+4*i)>>31))continue;
        const unsigned route=rd(d.gr0.va,0xc00+4*i);
        if((route&0x300ff)==d.bank){log3("SHARED",i,route,d.bank);return false;}
    }
    if(uint64_t(numpage+gDpu.bank)*page+4096>0x100000)return false;
    if (!mapMmio(gDpu.gr1, kSmmuPa + page, 0x1000ULL) ||
        !mapMmio(gDpu.cb, kSmmuPa + (uint64_t)(numpage + gDpu.bank) * page, 0x1000ULL)) {
        IOLog("HES DPU: REFUSED: bank %u map failed\n", gDpu.bank);
        return false;
    }
    const uint32_t cbar = rd(gDpu.gr1.va, 4u * gDpu.bank);
    gDpu.va64 = (rd(gDpu.gr1.va, 0x800u + 4u * gDpu.bank) & 1u) != 0u;
    gDpu.found[0] = rd(gDpu.cb.va, 0x10u);
    gDpu.found[1] = rd(gDpu.cb.va, 0x20u);
    gDpu.found[2] = rd(gDpu.cb.va, 0x24u);
    gDpu.found[3] = rd(gDpu.cb.va, 0x30u);
    gDpu.found[4] = rd(gDpu.cb.va, 0x38u);
    gDpu.found[5] = rd(gDpu.cb.va, 0x3cu);
    gDpu.found[6] = rd(gDpu.cb.va, 0x00u);
    gDpu.found[7] = rd(gDpu.cb.va, 0x04u);

    log3("BANK",cbar,d.found[6],rd(d.cb.va,0x58));
    if((rd(d.cb.va,0x58)&kFsrFault) || !d.va64)return false;
    if (((cbar >> 16) & 3u) != 1u || (gDpu.found[6] & 1u)) {
        IOLog("HES DPU: REFUSED: bank %u not stage1-off (CBAR=%08x SCTLR=%08x)\n",
                          gDpu.bank, cbar, gDpu.found[6]);
        return false;
    }

    const uint64_t panelBytes = (uint64_t)stride * height;
    gDpu.panelL3 = (uint32_t)((((gDpu.panel & 0x1fffffu) + panelBytes) + 0x1fffffu) >> 21);
    const uint32_t slotL3 = kSlots * (kSlotBytes >> 21) + kExternalL3;
    const uint32_t nPages = 3u + slotL3 + gDpu.panelL3;
    const size_t totalBytes = (size_t)nPages * 0x1000u;

    gDpu.ptBuf = IOBufferMemoryDescriptor::inTaskWithPhysicalMask(
        kernel_task, static_cast<IOOptionBits>(kIOMemoryPhysicallyContiguous) | static_cast<IOOptionBits>(kIODirectionInOut),
        totalBytes, 0x000000fffffff000ULL);
    if (!gDpu.ptBuf || gDpu.ptBuf->prepare() != kIOReturnSuccess) {
        IOLog("HES DPU: REFUSED: page table alloc failed (%u pages)\n", nPages);
        return false;
    }
    IOByteCount segLen = 0;
    gDpu.ptPa = gDpu.ptBuf->getPhysicalSegment(0, &segLen, kIOMemoryMapperNone);
    gDpu.ptVa = reinterpret_cast<uintptr_t>(gDpu.ptBuf->getBytesNoCopy());
    if (!gDpu.ptPa || (gDpu.ptPa&4095) || gDpu.ptPa+totalBytes>(1ull<<40) || !gDpu.ptVa || segLen < totalBytes) {
        IOLog("HES DPU: REFUSED: page table non-contiguous (seg=%llu < %zu)\n",
                          (unsigned long long)segLen, totalBytes);
        return false;
    }
    memset(reinterpret_cast<void *>(gDpu.ptVa), 0, totalBytes);

    ptTable(0)[kSlotBase >> 30] = ptTablePa(1) | 3ULL;
    ptTable(0)[gDpu.panel >> 30] = ptTablePa(2) | 3ULL;
    for (uint32_t k = 0; k < slotL3; ++k) {
        ptTable(1)[((kSlotBase >> 21) & 0x1ffu) + k] = ptTablePa(3u + k) | 3ULL;
    }
    for (uint32_t k = 0; k < gDpu.panelL3; ++k) {
        ptTable(2)[((gDpu.panel >> 21) & 0x1ffu) + k] = ptTablePa(3u + slotL3 + k) | 3ULL;
    }
    {
        uint64_t *l3 = ptTable(3u + slotL3);
        const uint32_t first = (gDpu.panel >> 12) & 0x1ffu;
        for (uint64_t off = 0; off < panelBytes; off += 0x1000ULL) {
            l3[first + (off >> 12)] = leafEntry(gDpu.panel + off);
        }
    }
    cleanRange(gDpu.ptVa, totalBytes);

    if(!owns(Panel) || rd(d.gr0.va,0xc00+smrN*4)!=s2cr || rd(d.cb.va,0)!=d.found[6] ||
       rd(d.mdss.va,Flush)!=0)return false;
    const auto before=frame();
    wr(d.cb.va,0x10,kTcr2_40Bit);
    wr(d.cb.va,0x20,uint32_t(d.ptPa));
    wr(d.cb.va,0x24,uint32_t(d.ptPa>>32)|(kAsid<<16));
    wr(d.cb.va,0x30,kTcr32Bit);
    wr(d.cb.va,0x38,kMair0);
    wr(d.cb.va,0x3c,0);
    if(!tlbAll()){bankBack();return false;}
    wr(d.cb.va,0,kSctlrOn);
    IOSleep(35);
    if(!(rd(d.cb.va,0)&1) || (rd(d.cb.va,0x58)&kFsrFault) || !advances(before,frame())){
        log3("BANK_FAIL",rd(d.cb.va,0x58),before,frame());
        bankBack();return false;
    }
    return true;
}

// Slots 0/1 are private copies. Slots 2 and above pin original RGhA or BGRA surfaces.
// All calls are serialized by the primary display work loop.
struct Slot {
    IOMemoryDescriptor *memory;
    OSObject *surface;
    uint32_t *cpu;
    bool prepared,half;
#ifdef HES_GUARDED_SCANOUT
    bool leased;
    unsigned char lease;
    unsigned lastUsed;
#endif
    void clear(){
        if(prepared)memory->complete();
        if(memory)memory->release();
        if(surface)surface->release();
        *this={};
    }
};
static Slot slots[kSlots];
static unsigned flips,attempt,reported,repeatedHalf;
constexpr unsigned addr(unsigned n){return kSlotBase+n*kSlotBytes;}
// The presenter owns the back buffer. The observer only borrows a wired
// front buffer. Publish the reservation before rechecking the front so the
// presenter can skip reuse without ever waiting for this thread.
static bool monitor;
static uintptr_t painting;
static unsigned beats,latchedFrames;
#ifdef HES_PANEL
#include "HesTelemetry.h"
static void drawProgress(uint32_t *pixels){hesPanel.draw(pixels,false);}
#else
static void drawProgress(uint32_t *pixels){
    static constexpr uint16_t glyph[]={
        0b111101101101111,0b010110010010111,0b111001111100111,
        0b111001111001111,0b101101111001001,0b111100111001111,
        0b111100111101111,0b111001010010010,0b111101111101111,
        0b111101111001111,0b101101111101101,0b111100111001111,
        0b111100110100100,0b111100110100111,0b111010010010010,
        // N P A U R: decoded count, paired once, active, all up, errors
        0b101111111111101,0b111101111100100,0b010101111101101,
        0b101101101101111,0b110101110101101
    };
    unsigned values[10]={__atomic_load_n(&beats,__ATOMIC_RELAXED),
        __atomic_load_n(&hes_ws_submit_ok,__ATOMIC_RELAXED),
        __atomic_load_n(&latchedFrames,__ATOMIC_RELAXED),
        __atomic_load_n(&hes_ws_submit_fail,__ATOMIC_RELAXED),
        __atomic_load_n(&hes_diag_contacts,__ATOMIC_RELAXED)};
    for(unsigned i=0;i<5;++i)values[5+i]=__atomic_load_n(&hes_diag_touch[i],__ATOMIC_RELAXED);
    for(unsigned i=0;i<10;++i){
        unsigned value=values[i];
        for(int col=6;col>=0;--col){
            unsigned bits=glyph[col?value%10:10+i];
            value/=10;
            for(unsigned y=0;y<20;++y){
                auto row=pixels+(H-128+(i/5)*24+y)*W+336+(i%5)*160+col*16;
                for(unsigned x=0;x<16;++x)
                    row[x]=(x<12 && (bits&(1u<<(14-y/4*3-x/4))))?
                        (col?0xffffffffu:0xff42efc0u):0xff101020u;
            }
        }
    }
}
#endif
static void progressTick(){
#ifdef HES_PANEL
    hesPanel.tick(mach_absolute_time());
#endif
    __atomic_add_fetch(&beats,1u,__ATOMIC_RELAXED);
    uintptr_t p=__atomic_load_n(&hes_panic_bgra,__ATOMIC_SEQ_CST);
    if(!p)return;
    __atomic_store_n(&painting,p,__ATOMIC_SEQ_CST);
    if(p==__atomic_load_n(&hes_panic_bgra,__ATOMIC_SEQ_CST)){
#ifdef HES_PANEL
        hesPanel.draw(reinterpret_cast<uint32_t *>(p),true);
        cleanRange(p+(H-430)*Stride,331*Stride);
#else
        drawProgress(reinterpret_cast<uint32_t *>(p));
        cleanRange(p+(H-128)*Stride,44*Stride);
#endif
    }
    __atomic_store_n(&painting,uintptr_t(0),__ATOMIC_SEQ_CST);
}
static void progressWorker(void *,wait_result_t){
    for(;;){progressTick();IOSleep(1000);}
}
static void publishFront(unsigned address){
    // Only 0/1 are wired for the rest of the boot. Direct slots can be unbound and
    // recycled by WindowServer, so never publish even a BGRA direct surface.
    static_assert(Stride==5760 && H==2304 && W==1440);
    uintptr_t cpu=0;
    if(address==addr(0) || address==addr(1))
        cpu=reinterpret_cast<uintptr_t>(slots[address==addr(1)].cpu);
    __atomic_store_n(&hes_panic_bgra,cpu,__ATOMIC_SEQ_CST);
    front=address;
    if(address==Panel)countDpu(BootReturns);
    else countDpu(Latches);
}
static bool unbind(unsigned n){
    if(front==addr(n))return false;
#ifdef HES_GUARDED_SCANOUT
    if(slots[n].leased)return false;
#endif
    auto table=ptTable(3+n*(kSlotBytes>>21));
    memset(table,0,HalfPages*8);
    cleanRange(reinterpret_cast<uintptr_t>(table),HalfPages*8);
    if(!tlbAll()){
        log3("TLB_FAIL",n,front,frame());
        disableDpu();
        return false; // quarantine the descriptor until reboot
    }
    if(n==repeatedHalf)repeatedHalf=0;
    slots[n].clear();
    return true;
}
static bool bind(unsigned n){
    Slot &s=slots[n];
    const unsigned pages=s.half?HalfPages:Pages;
    if(front==addr(n) || !s.memory || s.memory->getLength()<pages*4096ull ||
       s.memory->prepare()!=kIOReturnSuccess)return false;
    s.prepared=true;
    uint64_t *table=ptTable(3+n*(kSlotBytes>>21));
    static_assert(Bytes%4096==0 && HalfPages<kSlotBytes/4096);
    for(unsigned i=0;i<pages;){
        IOByteCount span=0;
        uint64_t pa=s.memory->getPhysicalSegment(uint64_t(i)*4096,&span,kIOMemoryMapperNone);
        if(span<4096)return false;
        const unsigned end=span/4096>=pages-i?pages:i+unsigned(span/4096);
        for(;i<end;i++,pa+=4096){
            if(!validPage(pa))return false;
            table[i]=leafEntry(pa);
        }
    }
    cleanRange(reinterpret_cast<uintptr_t>(table),pages*8);
    return tlbAll();
}
static bool gpuDone(){
    unsigned a=0,b=0,c=0,d=0;
    return native_adreno_both_rings_fences(&a,&b,&c,&d) && ready(a,b) && ready(c,d);
}
static void program(unsigned address,bool half,bool change){
    // Stage all active partitions before issuing the single CTL0 flush.
    for(unsigned i=0;i<4;i++)if(pipeMask&(1u<<i)){
        auto r=gDpu.mdss.va+Vig[i];
        if(change){
            Source src=wanted(i,half);
            wr(r,0,src.format);
            wr(r,4,src.unpack);
            wr(r,0x5c,src.pitch);
        }
        wr(r,0x4c,address);
    }
    wr(gDpu.mdss.va,Flush,gDpu.flushMask);
}
#ifdef HES_PANEL_CADENCE
static Cadence cadence;
// Startup selection, then TE-confirmed transitions on the display loop.
static unsigned cadenceHz=120;
#ifdef HES_DFPS
static uint64_t latchBudget();
#elif defined(HES_FAST_PRESENT) || defined(HES_EDGE_PRESENT)
static uint64_t latchBudget(){return timing::latchLimit(cadenceHz);}
#endif
#ifdef HES_GUARDED_SCANOUT
static LatchPace hesPace;
static TimerSlip hesSlip;
static unsigned paceShort,paceLong,paceDefault;
#endif
static uint64_t displayNowNs(){
    uint64_t ns=0;
    absolutetime_to_nanoseconds(mach_absolute_time(),&ns);
    return ns;
}
#ifdef HES_EDGE_PRESENT
// An HD224 flip can clear CTL_FLUSH and advance both INTF counters before
// the timer first sees a clear flush. In that case the renderer can resume.
// Keep the OLD slot quarantined until the original extra edge has occurred.
struct Overlap {
    struct Sample { unsigned ac,a4,stamp; };
    Sample start{};
    bool verified=false,armed=false;
    unsigned held=0,after=0,tries=0,armedCount=0,accepted=0,waits=0,failed=0;
#ifdef HES_GUARDED_SCANOUT
    unsigned privateRotations=0,directRotations=0,fullRotations=0;
#endif
    uint64_t waitNs=0;
    bool sample(Sample &s) const {
        if(!verified || !gDpu.live || monitor || edge.disabled ||
#ifndef HES_GUARDED_SCANOUT
           wide ||
#endif
           pipeMask!=3 || gDpu.flushMask!=0x20003 || te!=Dsi[0]+0x214 ||
           counter!=Dsi[0]+0xac)return false;
        const auto base=gDpu.mdss.va+Dsi[0];
        if(rd(base,0x2b4)!=refresh::single)return false;
        s.stamp=rd(base,0x214);
        s.ac=rd(base,0xac);
        s.a4=rd(base,0xa4);
        return s.stamp!=~0u && s.ac!=~0u && s.a4!=~0u &&
               s.ac==rd(base,0xac) && s.a4==rd(base,0xa4) && s.stamp==rd(base,0x214);
    }
    void arm(){
        ++tries;
        // Only use observations made AFTER the programming barrier and
        // before both VIGs have consumed their pending write.
        armed=false;
        if(!sample(start))return;
        const unsigned mask=rd(gDpu.mdss.va,Flush);
        armed=(mask&pipeMask)==pipeMask && !(mask&~gDpu.flushMask);
        if(armed)++armedCount;
    }
    bool matched(unsigned observed,unsigned protectedSlot=0) const {
        if(!armed || held!=protectedSlot || observed==~0u || observed-start.ac!=1)return false;
        // A three-buffer rotation can satisfy two conditions at the same edge.
        // It must also advance the exact counter that quarantined the old buffer.
        if(held && start.ac!=after)return false;
        Sample now{};
        if(!sample(now) || now.ac!=observed || now.a4-start.a4!=1)return false;
        const unsigned dt=now.stamp-start.stamp;
        return timing::matches(dt,cadenceHz);
    }
    void report(unsigned ms){
        char line[96];
        snprintf(line,sizeof(line),"MARK DPU PIPE %x %x %x %x %x %x %x",
                 ms,tries,armedCount,accepted,waits,unsigned(waitNs/1000000),failed);
        hes_record(line);
#ifdef HES_GUARDED_SCANOUT
        if(privateRotations || directRotations){
            snprintf(line,sizeof(line),"MARK DPU ROTATE %x %x %x %x",
                     ms,privateRotations,directRotations,fullRotations);
            hes_record(line);
        }
#endif
    }
};
static Overlap overlap;
#endif
#ifdef HES_GUARDED_SCANOUT
// A paired edge can confirm a frame before the old slot is reusable.
// Neither the current front nor the quarantined slot may lose its lease.
static void releaseUnscanned(){
    for(unsigned i=2;i<kBorrowEnd;++i){
        if(!slots[i].leased || front==addr(i) || overlap.held==addr(i))continue;
        hes_scanout_release(slots[i].lease);
        slots[i].leased=false;
    }
}
#endif
static void reportCadence(unsigned n,uint64_t submit){
    const auto now=displayNowNs();
    if(!counter || now<submit || !cadence.latch(now,now-submit,cadenceHz))return;
    // .117 sde_hw_intf_v1_get_status consults both config words and
    // uses either +0xa4 or +0xac. Preserve both counters for comparison.
    const auto base=gDpu.mdss.va+Dsi[0];
    const auto primary=frame(),alternate=rd(base,0xa4);
    char line[112];
    snprintf(line,sizeof(line),cadenceHz==165?"MARK DPU CAD165 %x %x %x %x %x %x %x %x %x":
        cadenceHz==240?"MARK DPU CAD240 %x %x %x %x %x %x %x %x %x":
        cadenceHz==185?"MARK DPU CAD185 %x %x %x %x %x %x %x %x %x":
        cadenceHz==90?"MARK DPU CAD90 %x %x %x %x %x %x %x %x %x":
        cadenceHz==60?"MARK DPU CAD60 %x %x %x %x %x %x %x %x %x":
        "MARK DPU CAD %x %x %x %x %x %x %x %x %x",
        unsigned(now/1000000),primary,n,cadence.shortTE,cadence.longTE,cadence.otherTE,
        cadence.slow,unsigned(cadence.waiting/1000000),alternate);
    hes_record(line);
#ifdef HES_EDGE_PRESENT
    overlap.report(unsigned(now/1000000));
#ifdef HES_GUARDED_SCANOUT
    if(paceShort || paceLong){
        snprintf(line,sizeof line,"MARK DPU PACE %x %x %x %x",
                 unsigned(now/1000000),paceShort,paceDefault,paceLong);
        hes_record(line);
        if(hesSlip.samples){
            snprintf(line,sizeof line,"MARK DPU SLIP %x %x %x %x %x",
                     unsigned(now/1000000),hesSlip.samples,hesSlip.average,hesSlip.adjusted,hesSlip.stalled);
            hes_record(line);
        }
    }
#endif
#endif
    if(n==1)log3("INTF",rd(base,0x2b4),rd(base,4),rd(base,0x288));
}
#endif
// A sample can be taken synchronously or from the same work loop's timer.
// Require a real interface edge AFTER the shadow register flush in both cases.
struct Latch {
    unsigned first=~0u,samples=0;
#ifdef HES_GUARDED_SCANOUT
    unsigned fastPolls=0,edgeRetries=0;
#endif
    int poll(){
        if(rd(gDpu.cb.va,0x58)&kFsrFault)return -1;
#ifdef HES_PANEL_CADENCE
        if(te && counter){
            const auto begin=displayNowNs();
            const auto stamp=rd(gDpu.mdss.va,te);
            const auto end=displayNowNs();
            cadence.observe(stamp,begin,end,cadenceHz);
#ifdef HES_GUARDED_SCANOUT
            if(overlap.verified && !edge.disabled && !monitor && gDpu.live)
                hesPace.observe(stamp,begin,end,cadenceHz);
            else hesPace={};
#endif
        }
#endif
        if(!(rd(gDpu.mdss.va,Flush)&gDpu.flushMask)){
            const auto f=frame();
            if(first==~0u)first=f;
            else if(advances(first,f))return 1;
        }else{
            first=~0u;
        }
        unsigned limit=50;
#ifdef HES_GUARDED_SCANOUT
        // Short samples must not consume the original timeout budget.
        // hes_dpu_poll independently enforces 50 ms of elapsed time.
        limit+=fastPolls;
#endif
        return ++samples>=limit?-1:0;
    }
    bool wait(){
        for(;;){
            const int result=poll();
            if(result)return result>0;
            IOSleep(1);
        }
    }
};
struct Flip {
    unsigned next=0;
    bool half=false;
#ifdef HES_EDGE_PRESENT
    unsigned protectedSlot=0;
#endif
#ifdef HES_TABLET_UI
    uint64_t press=0,submit=0;
#endif
#ifdef HES_PANEL_CADENCE
    uint64_t issued=0;
#endif
    Latch latch{};
    void begin(unsigned address,bool useHalf){
        next=address;
        half=useHalf;
        if(next!=Panel)countDpu(Programs);
#ifdef HES_TABLET_UI
        // Sample only a flip programmed after an accepted press. It may be
        // unrelated to the requested application response.
        press=next==Panel?0:__atomic_load_n(&hes_press_tick,__ATOMIC_ACQUIRE);
        submit=press?mach_absolute_time():0;
#endif
#ifdef HES_PANEL_CADENCE
        issued=displayNowNs();
#endif
        program(next,half,half!=wide);
    }
    bool finish(bool confirmed);
};
#ifdef HES_FAST_PRESENT
#if !defined(HES_CPU_SCANOUT) || !defined(HES_PANEL_CADENCE)
#error "Queued presentation requires private CPU slots and cadence timestamps"
#endif
static Flip queued;
#endif
#ifdef HES_IDLE_REFRESH
static void resumeScanout();
#endif
static bool readyToFlip(){
    if(!gDpu.live)return false;
#ifdef HES_FAST_PRESENT
    if(queued.next)return false;
#endif
    const auto base=gDpu.mdss.va;
    if(rd(base,Flush) || (rd(gDpu.cb.va,0x58)&kFsrFault) || !owns(front,wide)){
        log3("LOST",front,rd(base,Flush),rd(gDpu.cb.va,0x58));
        disableDpu();
        return false;
    }
#ifdef HES_IDLE_REFRESH
    resumeScanout();
#endif
    return true;
}
bool Flip::finish(bool confirmed){
    const auto base=gDpu.mdss.va;
    if(confirmed && !rd(base,Flush) && !(rd(gDpu.cb.va,0x58)&kFsrFault) && owns(next,half)){
        wide=half;
        publishFront(next);
#ifdef HES_GUARDED_SCANOUT
        releaseUnscanned();
#endif
#ifdef HES_TABLET_UI
        if(press && press<=submit && __atomic_compare_exchange_n(&hes_press_tick,&press,
                uint64_t(0),false,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE)){
            uint64_t queueNs=0,latchNs=0;
            absolutetime_to_nanoseconds(submit-press,&queueNs);
            absolutetime_to_nanoseconds(mach_absolute_time()-submit,&latchNs);
            // Keep long input stalls, startup and a sparse sample of normal
            // taps. Avoid formatting a log line on every gesture in a scroll.
            static unsigned taps;
            if(++taps<=16 || !(taps&7u) || queueNs+latchNs>=50000000ull){
                char msg[96];
                snprintf(msg,sizeof(msg),"MARK TAP flip=%u submit_us=%llu latch_us=%llu",
                        flips+1,(unsigned long long)(queueNs/1000),(unsigned long long)(latchNs/1000));
                hes_record(msg);
            }
        }
#endif
        bool borrowed=next!=Panel && next>=addr(2);
#ifdef HES_GUARDED_SCANOUT
        borrowed=borrowed && next<addr(kBorrowEnd);
#endif
        if(next==Panel || borrowed)repeatedHalf=0;
        if(next!=Panel){
            ++flips;
#ifdef HES_PANEL_CADENCE
            reportCadence(flips,issued);
#endif
            if(monitor)__atomic_store_n(&latchedFrames,flips,__ATOMIC_RELAXED);
            unsigned kind=half?4:(borrowed?2:1);
            if(!(reported&kind) || flips<=4 || !(flips&(flips-1)))
                log3(half?"RGBA16":kind==2?"ZERO":"FP16",flips,(next-kSlotBase)/kSlotBytes,frame());
            reported|=kind;
        }
        return true;
    }
    log3("REVERT",rd(base,Flush),rd(gDpu.cb.va,0x58),frame());
    disableDpu();
    // Keep all pages pinned if recovery cannot be confirmed. Never disable
    // translation with a nonidentity slot potentially still being fetched.
    bool restored=false;
    if(owns(next,half) && !(rd(base,Flush)&~gDpu.flushMask)){
        program(Panel,false,half || wide);
        restored=Latch{}.wait() && owns(Panel);
    }
    if(restored){
        bankBack();
        publishFront(Panel);wide=false;
#ifdef HES_GUARDED_SCANOUT
        overlap.held=0;
        releaseUnscanned();
#endif
    }
    log3("ROLLBACK",restored,rd(base,Flush),frame());
    return false;
}
#ifdef HES_EDGE_PRESENT
// The same serialized work loop calls this before lending out a writable
// slot. No user buffer, surface reference or swap pointer is retained.
static bool releasePrevious(){
    if(!overlap.held)return true;
    if(front==overlap.held || !gDpu.live)return false;
    Latch guard{};
    guard.first=overlap.after;
    const auto begin=displayNowNs();
    int result=guard.poll();
    if(!result){
        ++overlap.waits;
        // A long idle or a reset can exceed advances()'s bounded delta.
        // Reacquire two fresh observations, as for a synchronous switch.
        if(guard.first!=~0u && frame()!=guard.first)guard.first=~0u;
        do {
            const auto now=displayNowNs();
            if(now<begin || now-begin>=latchBudget())break;
            IOSleep(1);
            result=guard.poll();
        }while(!result);
        const auto end=displayNowNs();
        if(end>=begin)overlap.waitNs+=end-begin;
    }
    if(result!=1 || rd(gDpu.mdss.va,Flush) ||
       (rd(gDpu.cb.va,0x58)&kFsrFault) || !owns(front,wide)){
        ++overlap.failed;
        overlap.verified=false;
        log3("HOLD_FAIL",front,overlap.held,frame());
        // Do not hand a possibly scanned slot to a writer. Use the
        // existing, ownership-checked rollback and quarantine on failure.
        Flip previous{};
        previous.next=front;
        previous.finish(false);
        return false;
    }
    overlap.held=0;
#ifdef HES_GUARDED_SCANOUT
    releaseUnscanned();
#endif
    return true;
}
#endif
static bool switchTo(unsigned next,bool half=false){
    if(!readyToFlip())return false;
    if(next==front)return half==wide;
    Flip step{};
    step.begin(next,half);
    return step.finish(step.latch.wait());
}
#ifdef HES_HD224_120
#include "HesRates.h"
#include "hd224.h"
static unsigned panelHz=60;
#ifdef HES_INTF_120
struct HdRefresh {
    unsigned read(unsigned off){return rd(gDpu.mdss.va,Dsi[0]+off);}
    unsigned te(){return read(0x214);}
    unsigned ac(){return read(0xac);}
    unsigned a4(){return read(0xa4);}
    unsigned config(){return read(0x2b4);}
    uint64_t ns(){return displayNowNs();}
    void delay(){IOSleep(1);}
    bool owned(){
        return gDpu.live && front==Panel && !wide && pipeMask==3 && gDpu.flushMask==0x20003 &&
            counter==Dsi[0]+0xac && !(rd(gDpu.cb.va,0x58)&kFsrFault) &&
            !rd(gDpu.mdss.va,Flush) && owns(Panel) && read(4)==0x800000 &&
            read(0x284)==9 && read(0x288)==0x180080;
    }
    void set(unsigned n){wr(gDpu.mdss.va,Dsi[0]+0x2b4,n);}
    void record(const char *name,unsigned a,unsigned b,unsigned c){log3(name,a,b,c);}
};
#endif
#ifdef HES_DFPS
// Shared only on the serialized display work loop. An unfinished timing
// packet may own the FIFO across callbacks, including afterLatch().
static bool timingOwnsPage=false;
#endif
struct HdBus {
    MapWin host{};
    bool open(){return mapMmio(host,0x09ac0000,4096);}
    unsigned stamp(){return rd(gDpu.mdss.va,te);}
    void sleepMs(){IOSleep(1);}
    void delayUs(unsigned n){IODelay(n);}
    unsigned read(unsigned reg){return rd(host.va,reg);}
    void write(unsigned reg,unsigned val){wr(host.va,reg,val);}
#ifdef HES_DAILY
    bool runtime=false;
#endif
    bool owned(){
#ifdef HES_DAILY
#ifdef HES_DFPS
        if(runtime && timingOwnsPage)return false;
#endif
        if(runtime)return gDpu.live && !monitor && !queued.next &&
            !rd(gDpu.mdss.va,Flush) && !(rd(gDpu.cb.va,0x58)&kFsrFault) && owns(front,wide);
#endif
        return owns(Panel) && !rd(gDpu.mdss.va,Flush);
    }
    void record(const char *name,unsigned a,unsigned b,unsigned c){log3(name,a,b,c);}
};
#ifdef HES_DAILY
#include "HesDailyIO.inc"
#ifdef HES_IDLE_REFRESH
struct DesktopRefresh : HdRefresh {
    bool owned(){
        return gDpu.live && front!=Panel && !monitor && !queued.next && !edge.disabled &&
            overlap.verified && ::te==Dsi[0]+0x214 && counter==Dsi[0]+0xac && pipeMask==3 &&
            gDpu.flushMask==0x20003 && !rd(gDpu.mdss.va,Flush) &&
            !(rd(gDpu.cb.va,0x58)&kFsrFault) && owns(front,wide) &&
            read(4)==0x800000 && read(0x284)==9 && read(0x288)==0x180080;
    }
};
static refresh::Idle idleRefresh{};
// Only report verified transitions, never each key scan. A GPU job may
// independently revoke this hint until the display has gone active again.
static void publishQuiet(bool quiet){
    static bool announced=false;
    if(quiet==announced)return;
    announced=quiet;
    hes_display_quiet(quiet);
}
static void resumeScanout(){
    publishQuiet(false);
#ifdef HES_DFPS
    // Never invoke the divider state machine while DCS owns the rate.
    idleRefresh.activity=displayNowNs()/1000000ull;
#else
    if(!idleRefresh.slow)return;
#ifdef HES_BLANK_PACE
    // Overlap::sample already requires single-rate mode. A hidden swap
    // at the inherited rate must complete through Latch::poll instead.
    if(idleRefresh.enabled && idleRefresh.blank &&
       __atomic_load_n(&hes_panel_blanked,__ATOMIC_ACQUIRE))return;
#endif
    DesktopRefresh bus{};
    idleRefresh.wake(bus,displayNowNs()/1000000ull);
#endif
}
#endif
#ifdef HES_DFPS
#include "HesDfps.h"
// Runtime LTPS DFPS on the stock timing-switch sequences. Uses the same
// strict ownership gate as DesktopRefresh; never writes +0x2b4 or resets a
// busy DSI host. The stock 60 Hz profile is the quiet rate; high is the
// startup-confirmed stock rate (60/90/120/165/185/240).
struct DfpsBus : HdBus {
    // Borrow the existing daily DSI host on the same serialized workloop.
    // DesktopRefresh is a different window (MDSS INTF), not DSI.
    DfpsBus(){host=daily.bus.host;runtime=true;}
    bool owned(){
        DesktopRefresh intf{};
        return daily.started && host.va && !daily.pending.bytes &&
            (timingOwnsPage || (!daily.retry && !daily.commandFailed &&
                               !daily.light.dirty && !daily.hasRequest())) &&
            intf.owned() && intf.config()==refresh::single;
    }
};
// The service thread reads only these scalars, never the mutable DCS
// transaction. Count changes only after the panel passed both TE windows.
static unsigned rateStats[6]={};
static HesRateControl rateControl{};
static void dfpsRecord(const char *tag,unsigned a,unsigned b,unsigned c){
    if(!strcmp(tag,"DFPSOK")){
        __atomic_add_fetch(rateStats+(b==60?1:2),1u,__ATOMIC_RELAXED);
        __atomic_store_n(rateStats,b,__ATOMIC_RELEASE);
    }else if(!strcmp(tag,"DFPSBACK")){
        __atomic_store_n(rateStats+3,a,__ATOMIC_RELEASE);
    }else if(!strcmp(tag,"DFPSREST")){
        __atomic_add_fetch(rateStats+4,1u,__ATOMIC_RELAXED);
        __atomic_store_n(rateStats,a,__ATOMIC_RELEASE);
    }
    log3(tag,a,b,c);
}
static void dfpsApply(unsigned hz){
    if(!timing::active(hz))return;
    cadenceHz=hz;
    __atomic_store_n(&hes_compositor_hz,int(hz),__ATOMIC_RELEASE);
    cadence.observing=cadence.fresh=false;
#ifdef HES_GUARDED_SCANOUT
    hesPace={};hesSlip.expected=0;
#endif
    if(!edge.disabled)edge.primed=false;
    __atomic_store_n(&panelHz,hz,__ATOMIC_RELEASE);
}
static hesdpu::dfps::Runner<DfpsBus,decltype(&dfpsRecord),decltype(&dfpsApply)> dfps{};
static void stepRate(uint64_t ms,bool quiet){
    DfpsBus link{};
    rateControl.update(ms,daily.light.dark,dfps);
    dfps.tick(link,ms,quiet,dfpsRecord,dfpsApply,rateControl.mode,daily.light.dark,rateControl.saved);
    timingOwnsPage=dfps.ownsPage();
    rateControl.update(ms,daily.light.dark,dfps);
}
static uint64_t latchBudget(){
    return timing::latchLimit(dfps.confirmed()?cadenceHz:60u);
}
#endif
#endif
#endif
} // namespace
#ifdef HES_DAILY
extern "C" unsigned hes_daily_tick(){
    uint64_t ns=0;
    absolutetime_to_nanoseconds(mach_absolute_time(),&ns);
#ifdef HES_DFPS
    const bool wasDark=daily.light.dark;
#endif
    daily.tick(ns/1000000ull);
#ifdef HES_BLANK_PACE
    // Touch suppression starts before the DSI command is issued. Require
    // the completed zero brightness transaction before slowing the desktop.
    const bool hidden=daily.started && daily.light.dark && daily.light.applied==0 &&
        !daily.light.dirty && !daily.pending.bytes && !daily.commandFailed &&
        __atomic_load_n(&hes_panel_dark,__ATOMIC_ACQUIRE);
    if(__atomic_exchange_n(&hes_panel_blanked,unsigned(hidden),__ATOMIC_ACQ_REL)!=unsigned(hidden))
        log3("BLANK",unsigned(hidden),flips,unsigned(ns/1000000ull));
#endif
#ifdef HES_IDLE_REFRESH
    const bool busy=!daily.started || flips<64 || queued.next || daily.retry ||
        daily.light.dirty || daily.commandFailed || daily.pending.bytes || daily.hasRequest();
#ifndef HES_DFPS
    DesktopRefresh bus{};
    idleRefresh.tick(bus,ns/1000000ull,flips,
        __atomic_load_n(&hes_diag_touch[2],__ATOMIC_RELAXED),
        __atomic_load_n(&hes_ws_submit_ok,__ATOMIC_RELAXED),
        busy
#ifdef HES_BLANK_PACE
        ,hidden
#endif
        );
    publishQuiet(!busy && idleRefresh.enabled && idleRefresh.slow && !idleRefresh.checking &&
                 idleRefresh.last==idleRefresh.changed &&
                 (!idleRefresh.blank || ns/1000000ull-idleRefresh.activity>=idleRefresh.quietMs));
#else
    // Reuse the existing input counters and quiet interval, without
    // polling or writing the legacy +0x2b4 transfer divider.
    const uint64_t ms=ns/1000000ull;
    const unsigned inputs=__atomic_load_n(&hes_diag_touch[2],__ATOMIC_RELAXED);
    const unsigned ws=__atomic_load_n(&hes_ws_submit_ok,__ATOMIC_RELAXED);
    auto &idle=idleRefresh;
    if(!idle.activity || ms<idle.activity || busy || (wasDark && !daily.light.dark) || flips!=idle.serial ||
       inputs!=idle.touch || ws!=idle.submits)idle.activity=ms;
    idle.touch=inputs;idle.serial=flips;idle.submits=ws;
    const bool quiet=idle.enabled && !busy && (hidden || ms-idle.activity>=idle.quietMs);
    if(idle.enabled && daily.started && daily.bus.host.va && te==Dsi[0]+0x214){
        stepRate(ms,quiet);
        if(!overlap.verified || edge.disabled)rateControl.off();
    }else rateControl.off();
    publishQuiet(quiet && dfps.confirmed() && dfps.current==60 && ms-idle.activity>=idle.quietMs);
    // Sample faster than TE only during confirmation. Key repeat has
    // its own deadline and the normal timer remains unchanged at idle.
    if(dfps.fast(ms) || daily.urgent())return 1;
    if(dfps.busy())return 2;
#endif
#endif
    return daily.delay();
}
extern "C" void hes_daily_stop(){
#ifdef HES_BLANK_PACE
    __atomic_store_n(&hes_panel_blanked,0u,__ATOMIC_RELEASE);
#endif
#ifdef HES_IDLE_REFRESH
    resumeScanout();
#endif
#ifdef HES_DFPS
    DfpsBus link{};
    rateControl.off();
    dfps.stop(link,dfpsRecord,displayNowNs()/1000000ull);
    timingOwnsPage=dfps.ownsPage();
#endif
    daily.stop();
}
#endif
#ifdef HES_HD224_120
extern "C" unsigned hes_hd224_rate(){return __atomic_load_n(&panelHz,__ATOMIC_ACQUIRE);}
#endif
#ifdef HES_DFPS
extern "C" unsigned hes_dfps_rate(){return hes_hd224_rate();}
extern "C" unsigned hes_dfps_busy(){return !dfps.confirmed()?1u:0u;}
extern "C" uint64_t hes_dfps_status(){return rateControl.status();}
extern "C" bool hes_dfps_request(uint64_t value,bool keep){
    return keep?rateControl.keep(value):rateControl.post(value);
}
extern "C" unsigned hes_dfps_slow(){
    // 60 Hz at boot can also mean that the high-rate probe failed.
    return idleRefresh.enabled && dfps.high>60 && dfps.current==60 &&
        dfps.changes && dfps.confirmed() && dfps.phase==decltype(dfps.phase)::Idle && !dfps.ownsPage() &&
        overlap.verified && !edge.disabled && hes_hd224_rate()==60;
}
extern "C" unsigned hes_dfps_changes(){
    return __atomic_load_n(rateStats+1,__ATOMIC_ACQUIRE)+__atomic_load_n(rateStats+2,__ATOMIC_ACQUIRE);
}
extern "C" void hes_dfps_snapshot(unsigned *out){
    for(unsigned i=0;i<6;i++)out[i]=__atomic_load_n(rateStats+i,__ATOMIC_ACQUIRE);
}
#endif
extern "C" void hes_dpu_start(uint64_t pa,unsigned w,unsigned h,unsigned stride){
    unsigned enabled=0;
    if(gDpu.tried || pa!=Panel || w!=W || h!=H || stride!=Stride ||
       !PE_parse_boot_argn("hes-dpu",&enabled,sizeof enabled) || !enabled)return;
    gDpu.tried=true;
    allowHalf=enabled==3;
    const bool valid=probe();
    if(valid && (enabled==2 || enabled==3))__atomic_store_n(&gDpu.live,setup(),__ATOMIC_RELEASE);
#ifdef HES_HD224_120
    if(gDpu.live && te && counter && owns(Panel)){
        HdBus bus{};
#ifdef HES_HD224_165
        HdRefresh initial{};
        const bool highReady=enabled==3 && te==Dsi[0]+0x214 && initial.owned() &&
                             initial.config()==refresh::inherited;
        unsigned selected=highReady?hd224::selectHigh(bus):hd224::select(bus);
#else
        const unsigned selected=hd224::select(bus);
#endif
#ifdef HES_INTF_120
        if(timing::high(selected) && te==Dsi[0]+0x214 && enabled==3){
            HdRefresh intf{};
            auto result=refresh::probe(intf,selected);
#ifdef HES_HD224_165
            if(selected==165 && result!=refresh::Confirmed){
                // Never publish the high mode without both advancing pipes.
                // On ambiguous ownership fall back to the guarded presenter
                // without sending more commands to a possibly foreign host.
                const bool restore=refresh::matches(intf,refresh::inherited) && bus.owned();
                log3("HIGHBACK",result,restore,selected);
                selected=restore?hd224::backTo120(bus):60;
                result=selected==120?refresh::probe(intf,120):refresh::Skipped;
            }
#endif
            if(timing::high(selected))cadenceHz=selected;
#ifdef HES_EDGE_PRESENT
            overlap.verified=result==refresh::Confirmed;
#ifdef HES_IDLE_REFRESH
            idleRefresh.hz=cadenceHz;
            idleRefresh.enabled=overlap.verified;
#endif
#endif
            log3("AUTORESULT",result,intf.owned()?intf.config():~0u,selected);
        }
#endif
        __atomic_store_n(&panelHz,selected,__ATOMIC_RELEASE);
#ifdef HES_DFPS
        dfps.enable(selected);
        timingOwnsPage=dfps.ownsPage();
        __atomic_store_n(rateStats+5,dfps.enabled?selected:0,__ATOMIC_RELEASE);
#endif
        if(bus.host.map)bus.host.map->release();
        log3("RATE",selected,0,0);
    }
#endif
    unsigned diag=0;
    if(gDpu.live && PE_parse_boot_argn("hes-heart",&diag,sizeof diag) && diag==1){
        thread_t worker=nullptr;
        if(kernel_thread_start(progressWorker,nullptr,&worker)==KERN_SUCCESS){
            thread_deallocate(worker);
            monitor=true;
#ifdef HES_PANEL
            thread_t rank=nullptr;
            if(kernel_thread_start(rankWorker,nullptr,&rank)==KERN_SUCCESS)thread_deallocate(rank);
#endif
        }
        log3("HEART",monitor,0,0);
    }
    log3("HALF",allowHalf && gDpu.live,HalfFormat,HalfUnpack);
    log3("START",enabled,valid,gDpu.live);
}
// Called only as the legacy client timer transitions from stopped to
// armed on the display workloop. Leave non-165 and fallback paths alone.
extern "C" void hes_dpu_arm_sync(uint64_t now,uint64_t interval){
#if defined(HES_PANEL_CADENCE) && defined(HES_HD224_165)
    if(!interval || cadenceHz<165 || !gDpu.live || monitor || edge.disabled ||
#ifdef HES_DFPS
       !dfps.confirmed() || hes_hd224_rate()!=cadenceHz ||
#endif
       te!=Dsi[0]+0x214 || !counter || !edge.cold(now,interval))return;
    edge.prime(rd(gDpu.mdss.va,te),now,interval);
#else
    (void)now;(void)interval;
#endif
}
// 0 = software timer, 1 = poll again, 2 = send one notification.
extern "C" unsigned hes_dpu_sync(uint64_t now,uint64_t interval){
    countDpu(SyncCalls);
#ifdef HES_DFPS
    // Stock DFPS switched the physical panel below the startup cadence:
    // the hardware TE-edge prediction is no longer valid until restored.
    if(!dfps.confirmed() || hes_hd224_rate()!=cadenceHz){countDpu(Software);return 0;}
#endif
    if((!counter && !te) || edge.disabled){countDpu(Software);return 0;}
    const unsigned current=te?rd(gDpu.mdss.va,te):frame();
    if(!edge.poll(current,now,interval,te!=0))return 1;
    if(edge.disabled){
        countDpu(Software);
        if(te && counter){
            log3("TE_FAIL",te,counter,current);
            te=0;edge={};
            return 0;
        }
        log3("TIMER",te,counter,current);
        return 0;
    }
    static unsigned n;
    if(++n<=2 || !(n&1023))log3("VSYNC",n,te?1:2,current);
    countDpu(Edges);
    return 2;
}
#ifdef HES_FAST_PRESENT
// One outstanding transfer per serialized presenter. Only pixels in our own
// pinned CPU buffers may cross a timer boundary. The previous front and the
// in-flight slot stay unwritable until the same completion checks as switchTo.
extern "C" bool hes_dpu_submit(uint32_t *pixels){
#ifdef HES_EDGE_PRESENT
    if(overlap.held)return false;
#endif
    if(!gDpu.live || queued.next || monitor || wide || flips<2 ||
       (front!=addr(0) && front!=addr(1)) || attempt>1 || !pixels ||
       pixels!=slots[attempt].cpu || !slots[attempt].prepared || front==addr(attempt))
        return false;
    cleanRange(reinterpret_cast<uintptr_t>(pixels),Bytes);
    if(!readyToFlip())return false;
    queued.begin(addr(attempt),false);
#ifdef HES_EDGE_PRESENT
    overlap.arm();
#endif
    return true;
}
// 0 = pending, 1 = confirmed, -1 = no pending transfer or failed.
// Cancellation and timer failure synchronously settle the same operation.
#ifdef HES_GUARDED_SCANOUT
extern "C" unsigned hes_dpu_poll_us(){
    if(!queued.next || !overlap.verified || !overlap.armed || edge.disabled ||
       monitor || !gDpu.live || !te || !counter)return 1000;
    auto &latch=queued.latch;
    const auto now=displayNowNs();
    if(now<queued.issued || now-queued.issued>=2*timing::period(cadenceHz)-166666ull)return 1000;
    // A recent TE with a lagging frame counter must not add a long sleep.
    const bool waiting=(latch.first==~0u || latch.first==overlap.start.ac) &&
                       hesPace.stamp==overlap.start.stamp;
    // TE can precede CTL deassertion or one of the two INTF counters.
    // A new stamp makes the predicted age small again. Do not interpret
    // that as permission to sleep for a millisecond on this same flip.
    // Share the six short callbacks with the pre-TE bracket. Only the
    // regular poll may confirm, rotate or release the old front.
    const unsigned credits=latch.fastPolls<6?6-latch.fastPolls:0;
    unsigned us;
    if(credits && latch.edgeRetries<2 &&
       hesPace.justAdvanced(overlap.start.stamp,queued.issued,now,cadenceHz)){
        ++latch.edgeRetries;
        us=180;
    }else us=hesPace.delay(now,waiting,credits,cadenceHz);
    if(cadenceHz>=165)
        us=hesSlip.arm(now,us,waiting && credits && hesPace.hi);
    if(us<1000){++latch.fastPolls;++paceShort;}
    else if(us>1000)++paceLong;
    else ++paceDefault;
    return us;
}
#endif
extern "C" int hes_dpu_poll(bool drain){
    if(!queued.next)return -1;
#ifdef HES_EDGE_PRESENT
    bool paired=false;
#endif
#ifdef HES_GUARDED_SCANOUT
    if(drain)hesSlip.expected=0;
    else if(hesSlip.expected)hesSlip.observe(displayNowNs());
#endif
    int status=queued.latch.poll();
    if(!status){
        const auto now=displayNowNs();
        if(now<queued.issued || now-queued.issued>=latchBudget())status=-1;
        else if(!drain){
#ifdef HES_EDGE_PRESENT
            // Never use a bare TE, timer expiry or a register write as a
            // completion. finish() still checks CTL, SMMU and both pipes.
            if(now-queued.issued<2*timing::period(cadenceHz)+1 && overlap.matched(queued.latch.first,queued.protectedSlot)){
                paired=true;
                overlap.held=front;
                overlap.after=queued.latch.first;
                ++overlap.accepted;
                status=1;
            }
#endif
            if(!status)return 0;
        }
        else status=queued.latch.wait()?1:-1;
    }
    const bool ok=queued.finish(status>0);
#ifdef HES_EDGE_PRESENT
#ifdef HES_GUARDED_SCANOUT
    if(ok && queued.protectedSlot){
        if(queued.next>=addr(2) && queued.next<addr(kBorrowEnd))++overlap.directRotations;
        else ++overlap.privateRotations;
        if(!paired)++overlap.fullRotations;
    }
#endif
    // A full post-flush latch also covers the earlier edge. On failure
    // finish() alone can release the hold, after a confirmed rollback.
    if(ok && !paired && queued.protectedSlot && overlap.held==queued.protectedSlot){
        overlap.held=0;
#ifdef HES_GUARDED_SCANOUT
        releaseUnscanned();
#endif
    }
    if(!ok && (paired || queued.protectedSlot)){
        if(paired)--overlap.accepted;
        ++overlap.failed;
        overlap.verified=false;
    }
#endif
    queued={};
#ifdef HES_DAILY
    // A deferred brightness command is independent of GPU wake votes.
    if(ok && !drain && daily.retry)daily.afterLatch(displayNowNs()/1000000ull);
#ifdef HES_DFPS
    // Take the first idle DSI window on activity, after retiring the
    // surface. Never start an idle downshift or preempt brightness here.
    if(ok && !drain && idleRefresh.enabled && daily.started && !daily.light.dark &&
       daily.bus.host.va && te==Dsi[0]+0x214 &&
       (dfps.busy() || dfps.recovering() || dfps.current!=(rateControl.mode?rateControl.mode:dfps.high) ||
        rateControl.ticket!=__atomic_load_n(&rateControl.posted,__ATOMIC_ACQUIRE))){
        const auto ms=displayNowNs()/1000000ull;
        idleRefresh.activity=ms;
        stepRate(ms,false);
    }
#endif
#endif
    return ok?1:-1;
}
#endif
extern "C" void hes_dpu_boot(){
#ifdef HES_FAST_PRESENT
    if(queued.next)hes_dpu_poll(true);
#endif
#ifdef HES_EDGE_PRESENT
    if(!releasePrevious())return;
#endif
    if(gDpu.live && front!=Panel)switchTo(Panel);
}
// Called by the same serialized presenter just after a successful latch.
extern "C" unsigned hes_dpu_front(){
    if(!gDpu.live || front==Panel)return kSlots;
    return (front-kSlotBase)/kSlotBytes;
}
#ifdef HES_GUARDED_SCANOUT
#include "HesGuardedDpu.inc"
#endif
static bool directSurface(OSObject *surface,IOMemoryDescriptor *memory,bool half){
#ifdef HES_CPU_SCANOUT
    // Same alternating CPU slots as the panel build, without a painter.
    return false;
#endif
    if(monitor)return false; // keep the scanout on CPU-owned slots
    if(half && !allowHalf)return false;
    if(!gDpu.live || !surface || !memory || !gpuDone())return false;
    for(unsigned i=2;i<4;i++)if(slots[i].memory==memory){
        // Retaining a descriptor does not prevent in-place producer writes.
        // Once confirmed, keep the alternating CPU targets for RGhA frames.
        // The slot owns the descriptor, even if its surface wrapper changes.
        if(front==addr(i)){
            if(half && wide && !repeatedHalf){
                repeatedHalf=i;
                if(!(reported&8)){reported|=8;log3("REUSE",flips,i,frame());}
            }
            return false;
        }
        if(half && repeatedHalf==i)return false;
        if(slots[i].surface==surface)
            return slots[i].half==half && switchTo(addr(i),half);
    }
    const unsigned n=front==addr(2)?3:2;
    Slot &s=slots[n];
    if(s.memory && !unbind(n))return false;
    memory->retain();surface->retain();
    s.memory=memory;s.surface=surface;s.half=half;
    if(!bind(n)){log3("MAP_FAIL",n,0,0);unbind(n);return false;}
    if(!gpuDone())return false;
    return switchTo(addr(n),half);
}
extern "C" bool hes_dpu_bgra(OSObject *surface,IOMemoryDescriptor *memory){
    return directSurface(surface,memory,false);
}
extern "C" bool hes_dpu_rgba16(OSObject *surface,IOMemoryDescriptor *memory){
    return directSurface(surface,memory,true);
}
extern "C" uint32_t *hes_dpu_target(){
    // Slots 0/1 are CPU-written, never submitted to the GPU. A busy
    // unrelated ring must not force a flip back to the stale boot image.
    // The caller waits for source writes separately before reading pixels.
    if(!gDpu.live)return nullptr;
#ifdef HES_FAST_PRESENT
    if(queued.next)return nullptr;
#endif
#ifdef HES_EDGE_PRESENT
    if(!releasePrevious())return nullptr;
#endif
    attempt=front==addr(0)?1:0;
    Slot &s=slots[attempt];
    if(s.memory && !s.cpu)return nullptr; // Never expose a GPU-private slot.
    if(!s.cpu){
        auto buffer=IOBufferMemoryDescriptor::inTaskWithOptions(kernel_task,kIODirectionInOut,Bytes,4096);
        s.memory=buffer;
        if(!buffer || !(s.cpu=static_cast<uint32_t *>(buffer->getBytesNoCopy())) || !bind(attempt)){
            log3("MAP_FAIL",attempt,0,0);
            unbind(attempt);hes_dpu_boot();disableDpu();return nullptr;
        }
    }
    if(monitor && __atomic_load_n(&painting,__ATOMIC_SEQ_CST)==uintptr_t(s.cpu))return nullptr;
    return s.cpu;
}
extern "C" bool hes_dpu_commit(uint32_t *pixels){
#ifdef HES_EDGE_PRESENT
    if(overlap.held)return false;
#endif
    if(!pixels || pixels!=slots[attempt].cpu || front==addr(attempt))return false;
#ifdef HES_FAST_PRESENT
    if(queued.next)return false;
#endif
    const bool leavingHalf=wide;
#ifdef HES_GUARDED_SCANOUT
    // switchTo releases the previous slot on success. Remember whether it
    // had an exclusive producer lease while that information is still live.
    const unsigned previous=hes_dpu_front();
    const bool borrowed=leavingHalf && previous>=2 && previous<kSlots && slots[previous].leased;
#endif
    if(monitor)drawProgress(pixels);
    cleanRange(reinterpret_cast<uintptr_t>(pixels),Bytes);
    if(!switchTo(addr(attempt)))return false;
    // Repeatedly changing the split pipes' pitch and unpack mode on adjacent
    // flips can expose partial frames. Keep native BGRA flips available.
    if(leavingHalf && allowHalf){
#ifdef HES_GUARDED_SCANOUT
        if(borrowed && !repeatedHalf){
            guardCounters.returned(flips);
            return true;
        }
#endif
        static bool seen;
        static unsigned last;
        if(repeatedHalf || (seen && unsigned(flips-last)<=8)){
            allowHalf=false;
            log3("STABLE",repeatedHalf ? flips-1 : last,flips,frame());
        }
        last=flips;
        seen=true;
    }
    return true;
}

#ifdef HES_DP
#include "../dp/HesScanout.inc"
#endif
