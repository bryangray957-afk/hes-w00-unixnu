// HES-W00 THESCI1500, canoe. Boot-resident IRQ context; no SPI in the ISR.
#include <IOKit/IODeviceMemory.h>
#include <IOKit/IOLib.h>
#include <kern/thread.h>
#include <kern/clock.h>
#include <mach/kmod.h>
#include <libkern/c++/OSMetaClass.h>
#include "HesGoodix.h"
#include "HesTouch.h"
#include "HesTouchBoard.h"
#if defined(HES_DAILY) && defined(HES_AFE_PAIR) && defined(HES_TOUCH_QUIET_START)
extern "C" unsigned hes_panel_dark;
#endif
#ifdef HES_TOUCH_DIAG
#include "HesTouchPath.h"
extern "C" { unsigned hes_touch_live[7]; }
#endif
#include "QcomRpmh.h"
#if defined(HES_DAILY)
extern "C" bool hes_rsc_vote(volatile uint32_t *,const unsigned *,const unsigned *,unsigned);
#endif
// FB v1. Zero is reserved for builds without Goodix. These are milestones,
// not a liveness counter. Bit 7 marks worker creation failure or return.
#include "HesTouchStage.h"
#ifdef HES_TOUCH_GPI
#include <IOKit/IOBufferMemoryDescriptor.h>
#include <kern/task.h>
#include "HesSeDma.h"
extern "C" bool hes_touch_attach(hes::GpiDomain *,uint64_t);
#endif
extern "C" {
#include "GeniSpi.h"
extern unsigned hes_gui_events,hes_diag_contacts,hes_diag_touch[5];
unsigned hes_touch_stage=unsigned(TouchStage::Linked);
// Expose coarse milestones only. Never publish physical addresses or touches.
unsigned hes_touch_reason;
unsigned hes_goodix_frames(){
#ifdef HES_TOUCH_DIAG
    return __atomic_load_n(&hes_touch_live[3],__ATOMIC_RELAXED);
#else
    return ~0u;
#endif
}
extern volatile unsigned hes_ws_submit_ok;
extern unsigned hes_touch_desktop_submit;
void hes_record(const char *);
bool hes_start_digitizer();
#ifdef HES_HID_QUEUE_DIAG
void hes_start_hid_queue_diag();
#endif
kern_return_t OSKextLoadKextWithIdentifier(const char *);
IOReturn armcpu_spi_share(uint32_t,void (*)(void *),void *);
void hesHidInit() __asm__("__GLOBAL__sub_I_NativeHidInput.cpp");
}
extern kmod_info_t g_kernel_kmod_info;
extern "C" void hes_goodix_sleep(unsigned ms){IOSleep(ms);}
namespace {
static void touchStage(TouchStage stage){
    __atomic_store_n(&hes_touch_stage,unsigned(stage),__ATOMIC_RELEASE);
}
static void touchStopped(){
    __atomic_fetch_or(&hes_touch_stage,0x80u,__ATOMIC_RELEASE);
}
struct Window {
    IOMemoryMap *map;
    volatile uint32_t *base;
    bool open(uint64_t pa,unsigned bytes=4096){
        auto m=IODeviceMemory::withRange(pa,bytes);
        if(!m)return false;
        map=m->map(kIOMapAnywhere|kIOMapInhibitCache);
        m->release();
        if(!map || map->getLength()<bytes)return false;
        base=reinterpret_cast<volatile uint32_t *>(map->getVirtualAddress());
        return base!=nullptr;
    }
    uint32_t read(unsigned off)const{
        uint32_t v=base[off/4];
        __asm__ volatile("dmb oshld" ::: "memory");
        return v;
    }
    void write(unsigned off,unsigned val){
        base[off/4]=val;
        __asm__ volatile("dsb osh" ::: "memory");
    }
    void update(unsigned off,unsigned mask,unsigned val){write(off,(read(off)&~mask)|(val&mask));}
};
static Window vote,halt,rcg,pins,rst,intr,se,wrap,rsc,db;
static geni_spi spi;
static hes::SpiClock clockChoice;
static unsigned pending;
static unsigned rd(void *p,unsigned o){return static_cast<Window *>(p)->read(o);}
static void wr(void *p,unsigned o,unsigned v){static_cast<Window *>(p)->write(o,v);}
static void delay(void *,unsigned us){IODelay(us);}
static void markTransport(const char *kind,unsigned a,unsigned b,unsigned c,unsigned d){
    char line[92];
    snprintf(line,sizeof(line),"MARK THP BUS %s %x %x %x %x",kind,a,b,c,d);
    hes_record(line);
}
#ifdef HES_TOUCH_GPI
struct GpiIO {
    Window channels;
    hes::GpiDomain domain{};
    hes::GpiSpi engine{};
    hes::SeDma fallback{};
    IOBufferMemoryDescriptor *pinned=nullptr;
    uint8_t *data=nullptr;
    unsigned instance=0,divider=0,retries=0;
    bool attempted=false,selected=false,reported=false;
    unsigned read(unsigned reg){return channels.read(instance*hes::GpiSpi::stride+reg);}
    void write(unsigned reg,unsigned v){channels.write(instance*hes::GpiSpi::stride+reg,v);}
    bool live(){return domain.live();}
    bool seOnly(){return !domain.routes.dual();}
    static void delay(){IODelay(1);}
    // The GPI master and its page table walker are both dma-coherent.
    static void publish(void *,unsigned){__asm__ volatile("dsb oshst" ::: "memory");}
    static void acquire(){__asm__ volatile("dmb oshld" ::: "memory");}
    static void begin(unsigned n){
        // Both DMA doorbells have been rung. In the touch thread the
        // deadline sleep yields the CPU while SPI is still shifting data.
        // The wait loop must still verify both events and the DMA domain.
        const unsigned us=hes::GpiSpi::wireUs(n,spi.cur_speed_hz);
        if(us)IODelay(us);
    }
    static bool wait(unsigned i){
        if((i&127)==127)IOSleep(1);
        else IODelay(1);
        return i<3072;
    }
    bool claim(){
        using Space=hes::GpiSpace;
        using Spi=hes::GpiSpi;
        auto fail=[&](unsigned step,unsigned detail=0){
            domain.step=step;domain.detail=detail;return false;
        };
        if(!channels.open(Spi::block,Spi::stride*Spi::instances))return fail(0x10);
        unsigned states=0;
        auto selection=Spi::choose(*this,states);
        if(selection==Spi::Conflict)return fail(0x11,states);
        domain.wantGpi=selection==Spi::Available;
        pinned=IOBufferMemoryDescriptor::inTaskWithOptions(kernel_task,kIODirectionInOut,
                                                           Space::size,4096);
        if(!pinned)return fail(0x12);
        auto rc=pinned->prepare();
        if(rc!=kIOReturnSuccess){pinned->release();pinned=nullptr;return fail(0x13,rc);}
        auto discard=[&](){
            pinned->complete();pinned->release();pinned=nullptr;
        };
        uint64_t pa[Space::count];
        for(unsigned i=0;i<Space::count;++i){
            IOByteCount span=0;
            pa[i]=pinned->getPhysicalSegment(i*4096,&span,kIOMemoryMapperNone);
            if(span<4096){discard();return fail(0x14,i);}
        }
        auto va=static_cast<uint64_t *>(pinned->getBytesNoCopy());
        if(!Space::buildPages(va,pa)){discard();return fail(0x15);}
        // Recheck after the potentially blocking allocation.
        selection=Spi::choose(*this,states);
        if(selection==Spi::Conflict || (se.read(SE_GENI_STATUS)&GENI_STATUS_M_ACTIVE)){
            discard();return fail(0x16,states);
        }
        domain.wantGpi=selection==Spi::Available;
        domain.pause=[](unsigned us){IODelay(us);return true;};
        if(!hes_touch_attach(&domain,pa[0])){
            // Only pre-publication failures are safe to free.
            if(domain.step<4 || domain.step>=0x20)discard();
            return false;
        }
        data=reinterpret_cast<uint8_t *>(va)+Space::tables;
        markTransport("ROUTE",domain.routes.gpi,domain.routes.qup,instance,states);
        return true;
    }
};
static GpiIO gpi;
static bool startSeDma(){
    if(!gpi.fallback.start(gpi,spi,clockChoice.src,clockChoice.level))return false;
    gpi.selected=false;
    markTransport("SE_DMA",spi.cur_speed_hz,clockChoice.level,spi.info.if_disable,0);
    return true;
}
static int exchangeSeDma(const uint8_t *tx,uint8_t *rx,unsigned n){
    int rc=gpi.fallback.transfer(gpi,spi,tx,rx,n);
    if(rc)markTransport("DMA_FAIL",spi.last_tx_in,spi.last_rx_in,spi.snap_irq,gpi.domain.faultStatus());
    return rc;
}
static void gpiMode(){
    se.write(SE_GSI_EVENT_EN,0);
    se.write(SE_IRQ_EN,0);
    se.write(SE_GENI_M_IRQ_CLEAR,~0u);
    se.write(SE_GENI_S_IRQ_CLEAR,~0u);
    se.write(SE_DMA_TX_IRQ_CLR,~0u);
    se.write(SE_DMA_RX_IRQ_CLR,~0u);
    se.update(SE_GENI_CGC_CTRL,GENI_DEFAULT_CGC_EN,GENI_DEFAULT_CGC_EN);
    se.update(SE_DMA_GENERAL_CFG,15,15);
    se.write(GENI_OUTPUT_CTRL,GENI_DEFAULT_IO_OUTPUT_CTRL);
    se.write(GENI_FORCE_DEFAULT_REG,GENI_FORCE_DEFAULT);
    se.update(SE_GENI_M_IRQ_EN,GENI_M_CMD_DONE|GENI_M_TX_FIFO_WATERMARK|
              GENI_M_RX_FIFO_WATERMARK|GENI_M_RX_FIFO_LAST,0);
    se.update(SE_GENI_S_IRQ_EN,1,0);
    se.update(SE_GENI_DMA_MODE_EN,1,1);
    se.write(SE_GSI_EVENT_EN,15);
}
static bool startGpi(){
    if(gpi.attempted || (se.read(SE_GENI_STATUS)&GENI_STATUS_M_ACTIVE))return false;
    gpi.attempted=true;
    gpi.divider=(clockChoice.src-1)/(10000000u*spi.oversampling)+1;
    if(!gpi.claim()){
        __atomic_store_n(&hes_touch_reason,0x100u|(gpi.domain.step&255u),__ATOMIC_RELEASE);
        markTransport("DOMAIN",gpi.domain.step,gpi.domain.detail,gpi.instance,gpi.domain.ctl);
        return false;
    }
    if(gpi.seOnly())return startSeDma();
    gpiMode();
    gpi.selected=gpi.engine.start(gpi,gpi.data,clockChoice.level,gpi.divider);
    markTransport("GPI",gpi.engine.step,gpi.engine.status,gpi.instance,gpi.divider);
    if(!gpi.selected){
        bool idle=gpi.engine.stop(gpi);
        se.write(SE_GSI_EVENT_EN,0);
        if(idle && startSeDma())return true;
    }
    return gpi.selected;
}
#endif
static int exchange(const uint8_t *tx,uint8_t *rx,unsigned n){
#ifdef HES_TOUCH_GPI
    if(gpi.fallback.enabled)return exchangeSeDma(tx,rx,n);
    if(!gpi.selected){
#endif
        int rc=geni_spi_transfer(&spi,tx,rx,n,0);
        static bool reported;
        if(rc && !reported){
            reported=true;
            markTransport("FIFO",spi.snap_irq,spi.snap_status,spi.snap_txfs,spi.snap_rxfs);
        }
#ifdef HES_TOUCH_GPI
        if((rc!=GENI_ERR_TIMEOUT && rc!=GENI_ERR_IO) || !startGpi())return rc;
        if(gpi.fallback.enabled)return exchangeSeDma(tx,rx,n);
    }
    auto &engine=gpi.engine;
    int rc=engine.transfer(gpi,tx,rx,n);
    if(rc && !gpi.reported){
        gpi.reported=true;
        markTransport("FAULT",engine.seen,engine.lastEvent,engine.status,gpi.domain.faultStatus());
    }
    while(rc && engine.stop(gpi) && !(se.read(SE_GENI_STATUS)&GENI_STATUS_M_ACTIVE)){
        if(gpi.retries<2){
            ++gpi.retries;
            gpiMode();
            if(engine.start(gpi,gpi.data,clockChoice.level,gpi.divider))
                rc=engine.transfer(gpi,tx,rx,n);
        }else{
            se.write(SE_GSI_EVENT_EN,0);
            if(startSeDma())return exchangeSeDma(tx,rx,n);
            break;
        }
    }
#endif
    return rc;
}
static bool clocks(){
    vote.update(8,hes::qupVotes,hes::qupVotes);
    for(unsigned retry=0;retry<500;retry++){
        unsigned state=halt.read(0x140)|halt.read(0x144)|halt.read(0x148)|halt.read(0x15c)|rcg.read(0x27c);
        if(!(state>>31))return true;
        IODelay(1);
    }
    return false;
}
static bool rail(unsigned addr,unsigned mv){
#if defined(HES_DAILY)
    const unsigned a[]={addr,addr+4},v[]={mv,1};
    if(!addr)return false;
    return hes::retryGoodixRail([&](){return hes_rsc_vote(rsc.base,a,v,2);},
                                [](unsigned ms){IOSleep(ms);});
#else
    // Only active TCS0. Do not take over a live transaction or pending completion.
    constexpr unsigned t=0xd00;
    auto l=qcom_rsc_layout(rsc.read(0));
    if(!(rsc.read(t+l.status)&1) || rsc.read(t+l.cmd_enable) || (rsc.read(t+l.irq_status)&1))return false;
    unsigned a[]={addr,addr+4},v[]={mv,1};
    QcomRpmhWrite w[16];
    unsigned n=qcom_rpmh_active_request(&l,0,a,v,2,w,16);
    if(!n)return false;
    unsigned saved=rsc.read(t);
    rsc.write(t,saved|1);
    for(unsigned i=0;i<n;i++)rsc.write(t+w[i].offset,w[i].value);
    bool ok=false;
    for(unsigned i=0;i<2000;i++){
        if(rsc.read(t+l.irq_status)&1){ok=true;break;}
        IODelay(1);
    }
    if(ok){
        n=qcom_rpmh_finish(&l,0,w,16);
        for(unsigned i=0;i<n;i++)rsc.write(t+w[i].offset,w[i].value);
        rsc.write(t+l.wait_for_cmpl,0);
    }
    rsc.write(t,saved);
    return ok;
#endif
}
static bool supplies(){
    constexpr unsigned bytes=0x20000;
    auto data=static_cast<uint32_t *>(IOMalloc(bytes));
    if(!data)return false;
    for(unsigned i=0;i<bytes/4;i++)data[i]=db.base[i];
    auto raw=reinterpret_cast<const uint8_t *>(data);
    QcomRpmhResource io={},vcc={};
    bool found=!qcom_cmd_db_find(raw,bytes,"L4B_E0",&io) &&
               !qcom_cmd_db_find(raw,bytes,"L14B_E0",&vcc);
    IOFree(data,bytes);
    if(!found || !io.address || !vcc.address || io.address==vcc.address ||
       ((io.address|vcc.address)&3))return false;
    return hes::goodixPowerOn([](bool high){
        // Preload the output latch before changing the GPIO direction.
        rst.update(4,2,high?2:0);
        if(!high)rst.update(0,0x3ff,0x240);
        return (rst.read(0)&0x3ff)==0x240 && (rst.read(4)&2)==(high?2u:0u);
    },[&](unsigned index,unsigned mv){
        return rail(index?vcc.address:io.address,mv);
    },[](unsigned ms){IOSleep(ms);});
}
static bool controller(){
    if(!clocks())return false;
    spi.se={&se,rd,wr,delay};spi.wrapper={&wrap,rd,wr,delay};
    spi.poll_only=1;spi.poll_limit=16000;
    if(geni_spi_read_info(&spi) || spi.info.protocol!=GENI_PROTO_SPI || (se.read(SE_GENI_STATUS)&1))return false;
    unsigned version=spi.info.qup_hw_version;
    spi.oversampling=(version>>16)==0x1000?2:1;
    auto &c=clockChoice;
    for(unsigned i=0;i<8;i++){
        unsigned r=0x28c+4*i;
        c.consider(hes::sourceRate(rcg.read(r+0x1c),rcg.read(r+0x5c),rcg.read(r+0x9c)),i,spi.oversampling);
    }
    if(!c.src)return false;
    markTransport("SE2",spi.info.if_disable,spi.info.hw_param0,c.level,c.actual);
    bool useGpi=false;
#ifdef HES_TOUCH_GPI
    if(spi.info.fifo_disabled || spi.info.tx_fifo_depth<4 || spi.info.fifo_width_bits!=32){
        useGpi=startGpi();
        // HES returned a permanent FIFO timeout with IF_DISABLE=1. Never
        // start a PIO command after a failed DMA handoff on that engine.
        if(!useGpi)return false;
    }
#endif
    if(useGpi)spi.cur_speed_hz=c.actual;
    else{
#ifndef HES_TOUCH_GPI
        spi.allow_fifo_disabled=1;
#endif
        if(geni_spi_init(&spi) || geni_spi_setup(&spi,0,0) ||
           geni_spi_set_clock(&spi,10000000,c.src,c.level))return false;
    }
    unsigned capable=0,changed=0;
    for(unsigned i=0;i<4;i++){
        unsigned off=i*4096,old=pins.read(off),cfg=hes::spiPin(old);
        if(old&(1u<<11))capable|=1u<<i;
        if((old^cfg)&(1u<<12))changed|=1u<<i;
        pins.write(off,cfg);
        unsigned mask=0x3ffu|((old&(1u<<11))?(1u<<12):0u);
        if((pins.read(off)^cfg)&mask){hes_record("MARK THP PAD FAIL");return false;}
    }
    char line[80];
    snprintf(line,sizeof(line),"MARK THP PADS capable=%x claimed=%x",capable,changed);
    hes_record(line);
    intr.update(0,0x3ff,0xc0);
    return true;
}
static void interrupt(void *){
    if(!(intr.read(12)&1))return;
    intr.write(12,0);
    __atomic_store_n(&pending,1u,__ATOMIC_RELEASE);
}
static void run(){
    hes::TouchStart gate;
    touchStage(TouchStage::WaitDesktop);
    hes_record("MARK THP WAIT");
#ifdef HES_TOUCH_AFTER_DESKTOP
    constexpr bool autoLogin=true;
#else
    constexpr bool autoLogin=false;
#endif
    for(;;){
        unsigned events=__atomic_load_n(&hes_gui_events,__ATOMIC_ACQUIRE);
        if(events&(1u<<15))return;
        bool armed=gate.armed;
        bool submitted=__atomic_load_n(&hes_touch_desktop_submit,__ATOMIC_ACQUIRE)!=0;
        if(gate.ready(events,__atomic_load_n(&hes_ws_submit_ok,__ATOMIC_ACQUIRE),autoLogin,submitted))break;
        if(!armed && gate.armed){
            touchStage(TouchStage::WaitSubmit);
            hes_record("MARK THP DESKTOP WAIT SUBMIT");
        }
        IOSleep(100);
    }
    touchStage(TouchStage::HidInit);
    hes_record("MARK THP HID BEGIN");
    if(OSKextLoadKextWithIdentifier("com.apple.iokit.IOHIDFamily")!=KERN_SUCCESS){
        hes_record("MARK THP FAMILY");return;
    }
    OSKextLoadKextWithIdentifier("com.apple.iokit.IOHIDEventDriver");
    void *token=OSMetaClass::preModLoad(g_kernel_kmod_info.name);
    if(!token){hes_record("MARK THP PRELOAD FAIL");return;}
    hesHidInit();
    if(OSMetaClass::postModLoad(token) || !hes_start_digitizer()){
        hes_record("MARK THP HID");return;
    }
#ifdef HES_HID_QUEUE_DIAG
    hes_start_hid_queue_diag();
#endif
    touchStage(TouchStage::ControllerInit);
    if(!vote.open(0x152000)||!halt.open(0x123000)||!rcg.open(0x118000)||
       !pins.open(0xf128000,0x4000)||!rst.open(0xf10d000)||!intr.open(0xf19e000)||
       !se.open(0xa88000,0x4000)||!wrap.open(0xac0000,0x2000)||
       !rsc.open(0x18920000,0x10000)||!db.open(0x81c60000,0x20000)){
        __atomic_store_n(&hes_touch_reason,1u,__ATOMIC_RELEASE);
        hes_record("MARK THP MAP");return;
    }
    hes_record("MARK THP SE2 BEGIN");
    if(!controller()){
        if(!__atomic_load_n(&hes_touch_reason,__ATOMIC_ACQUIRE))
            __atomic_store_n(&hes_touch_reason,2u,__ATOMIC_RELEASE);
        hes_record("MARK THP SE2");return;
    }
    hes_record("MARK THP POWER BEGIN");
    if(!supplies()){
        __atomic_store_n(&hes_touch_reason,3u,__ATOMIC_RELEASE);
        hes_record("MARK THP RAIL");return;
    }
    hes_record("MARK THP RESET");
    static hes::Goodix panel;
#ifdef HES_AFE_AUDIT
    hes_record("MARK THP AFE INPUT ONLY");
#else
    panel.autoSensitivity=true;
    panel.stabilize=true;
#ifdef HES_AFE_PAIR
    hes_record("MARK THP AFE PAIRED");
#else
    hes_record("MARK THP CMR TWO SCANS");
#endif
#endif
    if(!panel.configure(&spi)){
        __atomic_store_n(&hes_touch_reason,4u,__ATOMIC_RELEASE);
        hes_record("MARK THP CONFIG FAIL");return;
    }
    panel.bus.exchange=exchange;
    unsigned attempts;
    auto id=panel.detect([](unsigned ms){IOSleep(ms);},attempts);
    bool identified=id==hes::Goodix::Standard || id==hes::Goodix::Alternate;
    // An unrecognized revision can only use the original HAL address.
    // It still needs a valid full frame before anything reaches HID.
    markTransport("IDENT",id,attempts,panel.bus.frameAddress,panel.bus.frameBytes);
    intr.update(8,0xff,0x7a);intr.write(12,0);
    bool shared=armcpu_spi_share(240,interrupt,&panel)==kIOReturnSuccess;
    if(shared)intr.update(8,1,1);
    hes_record(shared?"MARK THP IRQ":"MARK THP POLL");
    // The ISR only sets a pending bit. Finish the serialized mailbox
    // exchange before the polling loop issues its first frame read.
    hes::Goodix::Start start{};
    hes_goodix_start_frames(&panel,&start);
    markTransport("AFE",start.status,start.opcode,start.ack,start.layout);
    unsigned errors=0,frames=0,idle=0,polls=0,reported=0,backoff=0;
    bool touched=false,calibrated=false;
    unsigned probes=0,matricesSeen=0,invalidProbes=0,rejections=0;
#ifdef HES_TOUCH_QUIET_START
    const uint64_t quietStart=mach_absolute_time();
#endif
    touchStage(TouchStage::Reading);
    for(;;){
        __atomic_store_n(&hes_diag_touch[0],panel.decoded,__ATOMIC_RELAXED);
        IOSleep(2);
#if defined(HES_DAILY) && defined(HES_AFE_PAIR) && defined(HES_TOUCH_QUIET_START)
        const auto dark=__atomic_load_n(&hes_panel_dark,__ATOMIC_ACQUIRE)!=0;
        if(panel.wake.dark!=dark){
            panel.panelDark(dark);
            if(dark)hes_touch_cancel();
            markTransport("GATE",dark,panel.wake.blocked,panel.wake.rebases,frames);
        }
        const auto waiting=panel.wake.waiting;
        const auto rebases=panel.wake.rebases;
#endif
#ifdef HES_TOUCH_DIAG
        hes::countLive(hes::TouchLive::Loops);
#endif
#ifdef HES_TOUCH_GPI
        if((gpi.selected && !gpi.engine.running) || gpi.fallback.halted){
            __atomic_store_n(&hes_diag_touch[0],0u,__ATOMIC_RELAXED);
            hes_touch_cancel();hes_record("MARK THP BUS STOP");return;
        }
#endif
        // IRQ only means the handler was registered. Record observed
        // sources once, in thread context, with no logging in the ISR.
        unsigned source=__atomic_exchange_n(&pending,0u,__ATOMIC_ACQ_REL);
        // The GPIO latch can be set without delivery through the shared SPI.
        if(intr.read(12)&1){intr.write(12,0);source|=2;}
        if((source&1) && !(reported&(1u<<19))){
            reported|=1u<<19;hes_record("MARK THP EDGE ISR");
        }
        if((source&2) && !(reported&(1u<<20))){
            reported|=1u<<20;hes_record("MARK THP EDGE LATCH");
        }
        // A stuck-low line or a fresh edge must not bypass transport backoff.
        bool first=!frames && probes<4;
        if(first || backoff || (!source && (intr.read(4)&1))){
            source=8;
            if(panel.active && ++idle>=75){hes_touch_cancel();panel.clearTracks();panel.orientation.observe(nullptr,0);}
            if(++polls<hes::probeTicks(backoff,first,panel.active!=0))continue;
            polls=0;
            if(first)++probes;
#ifdef HES_TOUCH_DIAG
            hes::countLive(hes::TouchLive::Probes);
#endif
            auto state=panel.probe();
#ifdef HES_TOUCH_DIAG
            if(state==hes::Goodix::SpiError)hes::countLive(hes::TouchLive::SpiErrors);
#endif
            if(panel.liftAfterBlank(state,idle)){
                hes_touch_cancel();
                panel.clearTracks();
                panel.orientation.observe(nullptr,0);
            }
            if(!(reported&(1u<<state))){
                reported|=1u<<state;
                hes_record(state==hes::Goodix::SpiError?"MARK THP SPI FAIL":
                    state==hes::Goodix::Invalid?"MARK THP HEADER INVALID":
                    state==hes::Goodix::Unchanged?"MARK THP HEADER SAME":"MARK THP HEADER NEW");
                if(state==hes::Goodix::Invalid)
                    markTransport("HEADER",panel.headerStatus(),panel.bus.frameAddress,identified,0);
            }
            backoff=state==hes::Goodix::SpiError || (!first && state==hes::Goodix::Invalid);
            if(state==hes::Goodix::SpiError && panel.active){
                hes_touch_cancel();panel.reset();panel.orientation.observe(nullptr,0);
            }
            if(state==hes::Goodix::SpiError && (vote.read(8)&hes::qupVotes)!=hes::qupVotes)
                clocks();
            // Try a full transaction on the fourth short-read failure.
            // A verified controller can recover even if only full transfers
            // work. In backoff, never do this more than once per second.
            if(state==hes::Goodix::Invalid){
                if(++invalidProbes<4 || (!identified && !first))continue;
                invalidProbes=0;
            }else{
                invalidProbes=0;
                if(state!=hes::Goodix::Changed)continue;
            }
        }else if(!source){
            source=4;
            if(!(reported&(1u<<21))){
                reported|=1u<<21;hes_record("MARK THP LEVEL LOW");
            }
        }
        idle=polls=0;
        unsigned requested=panel.bus.frameBytes;
#ifdef HES_TOUCH_QUIET_START
        // A silent or malfunctioning controller must not start training on
        // the user's first gesture later in the session.
        if(panel.quiet.learning()){
            uint64_t elapsed;
            absolutetime_to_nanoseconds(mach_absolute_time()-quietStart,&elapsed);
            if(elapsed>=4000000000ull){
                panel.quiet.expire();
                hes_record("MARK THP QUIET EXPIRED");
            }
        }
#endif
#ifdef HES_DRAG_GUARD
        absolutetime_to_nanoseconds(mach_absolute_time(),&panel.drag.now);
#endif
        if(!hes_goodix_irq(&panel)){
#ifdef HES_TOUCH_DIAG
            hes::countLive(hes::TouchLive::Failures);
            if(panel.bus.failure==hes::ThpSession::Transfer)hes::countLive(hes::TouchLive::SpiErrors);
#endif
            if(panel.bus.failure==hes::ThpSession::Decode){
                unsigned reason=unsigned(panel.lastDecode);
                if(!(rejections&(1u<<reason))){
                    rejections|=1u<<reason;
                    markTransport("REJECT",reason,panel.bus.frameAddress,
                        panel.bus.retryBytes?panel.bus.retryBytes:requested,source);
                }
            }
            const unsigned bit=1u<<(8+unsigned(panel.bus.failure));
            if(!(reported&bit)){
                reported|=bit;
                char line[96];
                snprintf(line,sizeof(line),"MARK THP FAIL phase=%u spi=%d",
                    unsigned(panel.bus.failure),panel.bus.transferStatus);
                hes_record(line);
            }
            ++errors;
            if(panel.bus.failure==hes::ThpSession::Transfer)backoff=1;
            if(panel.bus.failure==hes::ThpSession::Transfer &&
               (vote.read(8)&hes::qupVotes)!=hes::qupVotes){
                bool restored=clocks();
                if(!(reported&(1u<<16))){
                    reported|=1u<<16;
                    hes_record(restored?"MARK THP CLOCK RESTORED":"MARK THP CLOCK FAIL");
                }
            }
            if(errors>=16){
                // A long run of rejected matrices can mean the resting
                // levels changed. Allow a fresh calibration after backoff.
                if(panel.bus.failure==hes::ThpSession::Decode &&
                   panel.lastDecode==hes::Goodix::BadPoints)panel.reset();
                hes_record("MARK THP BAD FRAME");
                IOSleep(500);
                errors=0;backoff=1;
                continue;
            }
            IOSleep(10);continue;
        }
        errors=backoff=invalidProbes=0;
#if defined(HES_DAILY) && defined(HES_AFE_PAIR) && defined(HES_TOUCH_QUIET_START)
        if(waiting!=panel.wake.waiting || rebases!=panel.wake.rebases ||
           (!dark && panel.wake.waiting && frames%1200==0))
            markTransport("RESUME",panel.wake.waiting,panel.wake.blocked,panel.wake.rebases,frames);
#endif
#ifdef HES_AFE_PAIR
        if(!frames || !(frames%1200)){
            const auto &sc=panel.selfCap;
            markTransport("CAP",sc.paired,sc.absent,sc.localized,sc.broad);
        }
#endif
#ifdef HES_AFE_AUDIT
        auto &a=panel.afe;
        if(a.frames==1 || !(a.frames%300)){
            markTransport("BLOCKS",a.layout,a.blocks,a.mutualBytes,a.selfBytes);
            markTransport("PAIRS",a.frames,a.paired,a.absent,a.shortSelf);
            markTransport("MUTUAL",a.mutual.low,a.mutual.high,a.mutual.fall,a.mutual.rise);
            markTransport("SELF",a.self.low,a.self.high,a.self.fall,a.self.rise);
            a.mutual={};a.self={};
        }
#endif
#ifdef HES_DRAG_GUARD
        {
            const auto &d=panel.drag;
#ifdef HES_TOUCH_TRACK
            static unsigned previousPeak=0,previousSamples=0;
            unsigned samples=d.weak+d.common;
            if(d.peak!=previousPeak || samples/8!=previousSamples/8 || (samples && !previousSamples)){
                previousPeak=d.peak;previousSamples=samples;
                char msg[96];
                snprintf(msg,sizeof(msg),"MARK TRACK ms=%u peak=%u weak=%u common=%u",
                         unsigned(d.now/1000000),d.peak,d.weak,d.common);
                hes_record(msg);
            }
#endif
            static unsigned lastEvent=~0u;
            unsigned events=d.extended+d.recovered+d.expired+d.palm+d.split;
            if(events!=lastEvent && (events<=16 || !(events&15))){
                lastEvent=events;
                char line[96];
                snprintf(line,sizeof(line),"MARK DRAG ext=%u back=%u end=%u palm=%u split=%u",
                         d.extended,d.recovered,d.expired,d.palm,d.split);
                hes_record(line);
            }
        }
#endif
#ifdef HES_TOUCH_DIAG
        // A tolerated cluster overflow consumed a scan but did not decode.
        if(panel.lastDecode==hes::Goodix::ValidHeader)hes::countLive(hes::TouchLive::Frames);
#endif
        if(panel.lastDecode==hes::Goodix::BadPoints && !(reported&(1u<<23))){
            reported|=1u<<23;
            hes_record("MARK THP SKIP SINGLE OVERFLOW");
        }
        if(panel.checksumRetry && !(reported&(1u<<22))){
            reported|=1u<<22;
            hes_record("MARK THP CHECKSUM RECOVERED");
        }
        if(panel.bus.retryBytes && !(reported&(1u<<17))){
            reported|=1u<<17;
            hes_record("MARK THP RESIZED");
        }
        if(panel.kind==10 || panel.kind==11){
            // Report the first single and multi-block frame separately.
            unsigned bit=1u<<(panel.kind-10+(panel.matrixCount>1?2:0));
            if(!(matricesSeen&bit)){
                matricesSeen|=bit;
                markTransport("MATRIX",panel.kind,panel.matrixCount,panel.bus.frameBytes,panel.warm());
            }
        }
        if(!frames)touchStage(TouchStage::FirstFrame);
        if(panel.warm()>=8 && !(reported&(1u<<18))){
            reported|=1u<<18;
            touchStage(TouchStage::Baseline);
            hes_record("MARK THP BASELINE");
        }
        if(++frames==1)hes_record("MARK THP FRAME");
#ifdef HES_TOUCH_QUIET_START
        if(panel.quiet.complete() && !(reported&(1u<<24))){
            reported|=1u<<24;
            markTransport("QUIET",panel.quiet.scans,panel.reference[0].limit,
                          panel.reference[1].limit,panel.threshold);
        }
#endif
        if(panel.orientation.done && !calibrated){calibrated=true;hes_record("MARK THP CALIBRATED");}
        if(panel.decoded)__atomic_add_fetch(&hes_diag_contacts,1u,__ATOMIC_RELAXED);
        if(panel.decoded && !touched){touched=true;hes_record("MARK THP CONTACT");}
    }
}
static void worker(void *,wait_result_t){
    run();
    touchStopped();
    thread_terminate(current_thread());
}
}
extern "C" void hes_touch_boot(){
    static unsigned started;
    if(__atomic_exchange_n(&started,1u,__ATOMIC_ACQ_REL))return;
    touchStage(TouchStage::Starting);
    thread_t th=nullptr;
    if(kernel_thread_start(worker,nullptr,&th)==KERN_SUCCESS)thread_deallocate(th);
    else {touchStopped();hes_record("MARK THP WORKER FAIL");}
}
