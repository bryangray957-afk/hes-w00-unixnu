// HES drives only the built-in DSI panel. Supply ArmCpu's optional display
// state for the static kernel link until an external display provider exists.
extern "C" { __attribute__((weak)) volatile uint32_t native_external_display_active=0; }
#ifdef HES_SYSTEM_ROOT
extern "C" void hes_record(const char *);
#endif
#ifdef HES_DESKTOP
extern "C" volatile uint32_t armcpu_smp_running, native_data_persist_state;
extern "C" volatile uint64_t native_data_persist_writes, native_data_persist_syncs, native_data_persist_errors;
extern "C" volatile unsigned hes_gpu_clients,hes_gpu_busy_pct;
extern "C" volatile unsigned hes_ws_submit_ok,hes_ws_submit_fail;
extern "C" unsigned hes_ws_activity[7],hes_present_counts[7];
#ifdef HES_DAILY_ROUTES
extern "C" void hes_launch_snapshot(unsigned *);
extern "C" void hes_health_snapshot(unsigned *,unsigned);
extern "C" unsigned hes_usb_clock_snapshot[6];
#endif
#ifdef HES_DPU
extern "C" unsigned hes_dpu_counts[7];
extern "C" bool hes_clock_sample(unsigned *);
#endif
extern "C" unsigned hes_diag_contacts,hes_diag_touch[5];
#ifdef HES_STORE_PROBE
extern "C" unsigned hes_persona_snapshot[6],hes_dock_snapshot[7];
extern "C" unsigned hes_ws_bsd[4],hes_ws_count,hes_watchdog_exits[2];
#endif
extern "C" unsigned hes_store_check;
#endif
extern "C++" {
struct JointTransition {
    JointTransition(){
        hesDiskEnter();
#ifdef HES_UFS_PIN_ROUTES
        canoeIO.routes.invalidate();
#endif
    }
    ~JointTransition(){IOLockUnlock(diskLock);}
};
static volatile uint32_t *jointMapped;
#ifdef HES_TOUCH_GPI
#include "../package/HesGpiDomain.h"
extern "C" unsigned hes_touch_stage;
extern "C" unsigned hes_touch_path[7];
#ifdef HES_TOUCH_DIAG
extern "C" unsigned hes_touch_live[7];
#ifdef HES_TOUCH_STABILITY
extern "C" unsigned hes_touch_stability[7];
#endif
#ifdef HES_TOUCH_QUIET_START
extern "C" unsigned hes_touch_quiet[7];
#endif
#ifdef HES_HID_QUEUE_DIAG
extern "C" bool hes_hid_queue_snapshot(unsigned *);
#endif
#endif
// One transition after the desktop starts. The USB worker owns its own
// snapshot, so it cannot adopt an unannounced SMR or race a partial edit.
static unsigned hesGpiRevision;
static hesufs::TouchRoutes hesGpiSlots;
#ifdef HES_DAILY_ROUTES
#include "../daily/HesRoutes.h"
static hes::ServiceRoutes hesServices;
#ifdef HES_VIDEO
extern "C" bool hes_video_bank(unsigned,bool);
extern "C" int hes_video_routes(unsigned *slots,unsigned count){
    if(count!=hes::ServiceRoutes::streams)return -1;
    if(!diskLock || !hesGrPage || !hesGrAttr)return 0;
    JointTransition lock;
    if(!diskIO.held())return -1;
    auto read=[](unsigned off){return diskIO.load(hesGrPage+off);};
    auto write=[](unsigned off,unsigned val){
        *reinterpret_cast<volatile uint32_t *>(hesGrPage+off)=val;
        hes::GpiDomain::barrier();
    };
    bool ok=hesServices.attachVideo(hesOccupancy.inv,jointCb?&jointInventory:nullptr,
                                    slots,read,write,hes_video_bank);
    return diskIO.held() && ok?1:-1;
}
#endif
extern "C" bool hes_service_route(unsigned slot,unsigned match,unsigned bank,bool reuse,bool remove){
    if(!diskLock || !hesGrPage || !hesGrAttr)return false;
    bool ok=false;
    {
        JointTransition lock;
        if(diskIO.held()){
            auto read=[](unsigned off){return diskIO.load(hesGrPage+off);};
            auto write=[](unsigned off,unsigned val){
                *reinterpret_cast<volatile uint32_t *>(hesGrPage+off)=val;
                hes::GpiDomain::barrier();
            };
            ok=hesServices.change(hesOccupancy.inv,jointCb?&jointInventory:nullptr,
                                  slot,match,bank,reuse,remove,read,write) && diskIO.held();
        }
    }
    char line[80];
    snprintf(line,sizeof line,"MARK DAILY ROUTE %u %u %d",slot,match&0x7fff,ok?(remove?2:1):-1);
    hes_record(line);
    return ok;
}
#endif
extern "C" bool hes_touch_attach(hes::GpiDomain *domain,uint64_t root){
    if(!domain)return false;
    unsigned freed=0;
    // Sec112 only emits this value when it released all CBs except 0 and 2.
    if(!diskLock || !hesGrPage || !hesGrAttr ||
       !PE_parse_boot_argn("ret183",&freed,sizeof(freed)) || freed!=0x52001001u){
        domain->step=0x20;domain->detail=freed;return false;
    }
    auto cb=reinterpret_cast<volatile uint32_t *>(ml_io_map(0x15084000,4096));
    if(!cb){domain->step=0x21;return false;}
    JointTransition lock;
    if(__atomic_load_n(&hesGpiRevision,__ATOMIC_RELAXED) || !diskIO.held()){
        domain->step=0x22;return false;
    }
    auto &inv=jointCb?jointInventory:hesOccupancy.inv;
    auto &slots=domain->routes;
    auto choose=[&](){
        return inv.chooseTouch(slots,domain->wantGpi,[](unsigned offset){
            return diskIO.load(hesGrPage+offset);
        }) && hesOccupancy.inv.canPinGpi(slots);
    };
    if(!choose()){
        // QUP1's SE DMA has its own SID. A busy or unavailable GPI
        // stream does not authorize any modification of that stream.
        domain->wantGpi=false;
        if(!choose()){domain->step=0x23;domain->detail=slots.qup;return false;}
    }
    __atomic_store_n(&hesGpiRevision,1u,__ATOMIC_SEQ_CST);
    hes::GpiDomain::barrier();
    bool ok=domain->attach(reinterpret_cast<volatile uint32_t *>(hesGrPage),
                           reinterpret_cast<volatile uint32_t *>(hesGrAttr),cb,root,inv);
    if(ok){
        hesGpiSlots=slots;
        hesOccupancy.inv.pinGpi(slots);
        if(jointCb)jointInventory.pinGpi(slots);
    }
    hes::GpiDomain::barrier();
    __atomic_store_n(&hesGpiRevision,ok?2u:3u,__ATOMIC_RELEASE);
    return ok && domain->live() && diskIO.held();
}
template<class Read> static hesufs::Routes hesUsbGpiAudit(hesufs::Inventory &inv,Read read){
    for(;;){
        auto start=__atomic_load_n(&hesGpiRevision,__ATOMIC_ACQUIRE);
        // Attach/detach take a fresh snapshot. Only a live EP0 scan can
        // enter this wait, and it never holds the disk transition lock.
        if(start==1){IOLockLock(diskLock);IOLockUnlock(diskLock);continue;}
#ifdef HES_DAILY_ROUTES
        auto version=hesServices.revision();
        if((version&1) || inv.serviceVersion!=version){
            // Copy the owner's verified expectations. Never take a new
            // snapshot of hardware here, as that would bless foreign edits.
            IOLockLock(diskLock);
            bool valid=jointCb && jointInventory.match[3]==0x80000040 &&
                       jointInventory.serviceVersion==hesServices.revision();
            if(valid)inv=jointInventory;
            IOLockUnlock(diskLock);
            if(!valid){hesufs::Routes failed{};failed.errors=64;return failed;}
            continue;
        }
#endif
        if(start==2 && !inv.gpi && inv.canPinGpi(hesGpiSlots))inv.pinGpi(hesGpiSlots);
        auto result=inv.comparePinned(read);
        hes::GpiDomain::barrier();
#ifdef HES_DAILY_ROUTES
        if(version!=hesServices.revision())continue;
#endif
        if(start==__atomic_load_n(&hesGpiRevision,__ATOMIC_ACQUIRE))return result;
    }
}
#endif
#include "../usb/stock243.h"
#include "../ufs/apps193.h"
#include "../usb/audit157.h"
#include "../usb/hs243.h"
#include "../usb/photo243.h"
#include "../usb/ss243.h"
#include "usb151.h"
#include "report154.h"
#include "../usb/trial192.h"
#include "../usb/cb3_243.h"
#ifdef HES_USB_DUAL_ROLE
#include "../usb/HesDualRole.h"
#endif
#include "../usb/reset178.h"
#include "../ufs/occupancy179.h"
#include "../ufs/start152.h"
#include "reason146.h"
}
extern "C" boolean_t PE_parse_boot_argn(const char *,void *,int);

static unsigned jointStart(){
    if(!diskLock || hes_frame_state!=8 || hes_frame_count!=hesBootFrames)return 1;
    {JointTransition lock;if(!diskIO.held())return 2;}
    unsigned stageHs243=0,handoffPhoto243=0;
    volatile const uint32_t *phyDomain243=nullptr;
    auto sync=[](){__asm__ volatile("dsb sy" ::: "memory");};
    Usb151 u;
    u.base.base.power.waitForClocks=true;
    u.base.base.power.jointStartup=true;
    static hesufs::Start152 startup;
    volatile uint32_t *gr=nullptr,*attr=nullptr,*cb=nullptr,*dwc=nullptr;
    volatile uint32_t *clockPage=nullptr;
    unsigned retained=~0u, modes=~0u;
    auto arg=[](const char *name)->unsigned{
#ifdef HES_DAILY_ROUTES
        // The 1024-byte ARM64 command line also carries the pool tag,
        // retention record and late USB plan. Match hes_handoff.compact.
        if(!strcmp(name,"usb135a"))name="hu0";
        else if(!strcmp(name,"usb135b"))name="hu1";
        else if(!strcmp(name,"usb135c"))name="hu2";
        else if(!strcmp(name,"usb135d"))name="hu3";
        else if(!strcmp(name,"cb136a"))name="hc0";
        else if(!strcmp(name,"cb136b"))name="hc1";
        else if(!strcmp(name,"plan153"))name="hp3";
#endif
        unsigned value=0;
        return PE_parse_boot_argn(name,&value,sizeof(value))?value:~0u;
    };
    retained=arg("ret183");modes=arg("mod183");
    // Exact D183 pair: both stable M=0, nonzero SCTLR, empty tables.
    // Only admit the existing halted probe, never infer DMA ownership.
    const bool inactivePair=retained==0x52001001u && modes==0x54849849u;

    if(!inactivePair)return 3;
    u.probe<hesufs::XnuPages>([&](unsigned pa){
        auto p=reinterpret_cast<volatile uint32_t *>(ml_io_map(pa,4096));
        if(pa==0x139000)clockPage=p;
        if(pa==0x150000)phyDomain243=p;
        if(pa==0x15000000)gr=p;
        if(pa==0x15001000)attr=p;
        if(pa==0x15083000)cb=p;
        if(pa==0xa60c000)dwc=p;
        return p;
    },sync,[](unsigned ms){IOSleep(ms);},[](){},arg);
#ifdef HES_DAILY_ROUTES
    // Keep the failed handoff visible locally when no USB log can leave
    // the tablet. Publish one immutable snapshot, never reread dead MMIO.
    {
        const auto &p=u.base.base.power;
        hes_usb_clock_snapshot[0]=p.before;
        hes_usb_clock_snapshot[1]=p.master;
        hes_usb_clock_snapshot[2]=p.phy;
        hes_usb_clock_snapshot[3]=p.cfg;
        hes_usb_clock_snapshot[4]=p.agg;
        __atomic_store_n(hes_usb_clock_snapshot+5,1u,__ATOMIC_RELEASE);
        char info[108];
        snprintf(info,sizeof info,"MARK DAILY USBGCC %u %x %u %u %u %u %u %u",u.state,
            u.base.flags,unsigned(p.inherited),p.before,p.master,p.phy,p.cfg,p.agg);
        hes_record(info);
    }
#endif
    // Usb151 has now checked the clock state and controller signature.
    if(u.state==2)return 0xd9010002u|(u.base.base.power.mismatch<<8);
    if(u.state!=0x37)return 0xd9010000u|u.state;
    auto delay243=[](unsigned us){
#ifdef HES_USB_DUAL_ROLE
        if(us==1000 || us==20000 || us==50000){IOSleep(us/1000);return;}
#endif
        IODelay(us);
    };
    hesusb::Hs243<decltype(sync),decltype(delay243)> hs243{dwc,nullptr,clockPage,sync,delay243};
    auto &mux243=hs243.q;
    bool triedMux=false;
    // Sample GCC only while the known controller profile is present.
    auto pipeSample243=[&]()->unsigned{
        if(!clockPage || !dwc || dwc[72]!=0x33313130u)return 0;
        unsigned stopped=0;
        constexpr unsigned offsets[]={10,11,26,27,28};
        for(unsigned i=0;i<5;i++){
            unsigned v=clockPage[offsets[i]];
            if(v==~0u || !(v&1u))return 0;
            stopped|=(v>>31)<<i;
        }
        if(stopped!=16u && stopped!=0)return 0;
        if(!triedMux){triedMux=true;mux243=reinterpret_cast<volatile uint32_t *>(ml_io_map(0xa6f8000,4096));}
        if(!mux243)return 0;
        sync();
        unsigned q=mux243[0x808/4],ss=dwc[176],hs=dwc[128];
        sync();
        if(q==~0u || ss==~0u || hs==~0u || q!=mux243[0x808/4] ||
           ss!=dwc[176] || hs!=dwc[128])return 0;
        if(q&0x109u)return 50;
        return (ss&0x80020000u) || (hs&0x80000040u)?49:(stopped?48:51);
    };
    auto sleepMs=[](unsigned ms){IOSleep(ms);};
    const unsigned beforePipe243=hs243.stablePipe(pipeSample243,sleepMs);
    if(beforePipe243!=48 && beforePipe243!=51)return beforePipe243;
    const bool runningPipe243=beforePipe243==51;
    hesufs::Usb152::Handoff handoff{arg("rel139"),arg("usb135a"),arg("usb135b"),
                                   arg("cb136a"),arg("cb136b")};
    hesufs::Plan153::Request local{arg("plan153"),arg("usb135c"),arg("usb135d")};
    local.localAsid=3;
    // This dedicated boot owns the peripheral before publication.
    // Reject any competing mapper, native controller or host stack.
    auto exclusive=[&](){
        if(!inactivePair || u.state!=0x37 || !dwc || !gr || !attr || !cb)return false;
        const char *names[]={"IOMapper","QcomDwc3Nub","QcomDwc3Xdci","QcomDwc3Xhci",
                             "AppleUSBXDCI","IOUSBHostDevice"
#ifdef HES_USB_DUAL_ROLE
                             ,"HesUsbHostNub","AppleUSBXHCI"
#endif
                             };
        // A sibling can publish while the tree is being traversed. Only
        // redo a torn traversal. A collision or size violation is final.
        for(unsigned pass=0;pass<3;pass++){
            if(pass)IOSleep(2);
            IORegistryIterator *it=IORegistryIterator::iterateOver(gIOServicePlane,kIORegistryIterateRecursively);
            if(!it)return false;
            unsigned count=0;
            bool ok=true;
            while(auto entry=it->getNextObject()){
                if(++count>4096){ok=false;break;}
                auto service=OSDynamicCast(IOService,entry);
                if(service)for(auto name:names)if(service->metaCast(name))ok=false;
                if(!ok)break;
            }
            const bool valid=it->isValid();
            it->release();
            if(!ok)return false;
            if(!valid)continue;
            if(!count)return false;
#ifdef HES_SYSTEM_ROOT
            if(pass)hes_record("MARK USB REGISTRY RETRY");
#endif
            return true;
        }
        return false;
    };
    using Stock=hesusb::Stock243;
    Stock board{};
#ifdef HES_USB_DUAL_ROLE
    auto usbMap=[](unsigned pa,unsigned size){
        return reinterpret_cast<volatile uint32_t *>(ml_io_map(pa,size));
    };
    hesusb::Qmp qmp{usbMap(hesusb::Ss243::commonPage,0x3000),
        const_cast<volatile uint32_t *>(phyDomain243),clockPage,usbMap(0xf13c000,4096)};
    hesusb::DualRole roles{{board,qmp,usbMap(0xa600000,0x8000)},gr,attr,cb,handoff,
                           arg("usb-ss")!=0,arg("usb-otg")!=0};
    if(!qmp.phy || !qmp.domain)return 0xe60e0000;
    if(!exclusive())return 0xe6010000;
    board=Stock{dwc,mux243,usbMap(Stock::linkPage,4096),usbMap(Stock::refPage,4096),
        usbMap(Stock::hsPage,4096),usbMap(Stock::eudPage,4096),
        {clockPage,phyDomain243,mux243,qmp.phy+1024,qmp.phy},runningPipe243,sync,delay243};
    Reason146 observer{};
    hs243.stock=&board;
    hs243.repeater=hesusb::Photo243::repeater(observer,usbMap,sync);
#endif
#ifdef HES_HWSCHED_RENDER
    stageHs243=hs243.preflight(gr,cb,sleepMs,runningPipe243,true);
    if(!stageHs243 && !board.parked && hs243.stablePipe(pipeSample243,sleepMs)!=beforePipe243)return 0xd905000au;
#else
    stageHs243=hs243.preflight(gr,cb,sleepMs,runningPipe243);
#endif
    if(stageHs243==1)return 0xd9050000u|beforePipe243;

    // Preserve both preflight masks without another controller read.
    if(stageHs243==7 && hs243.rejectionPhoto)return hs243.rejectionPhoto;
    if(stageHs243)return 0xd9000000|stageHs243;
#if defined(HES_SYSTEM_ROOT) && defined(HES_USB_DUAL_ROLE)
    if(board.parked){
        char msg[64];
        snprintf(msg,sizeof(msg),"MARK DAILY USBCLOCK %u %u %u",hs243.bootBulk,
                 unsigned(runningPipe243),unsigned(hs243.bootReset));
        hes_record(msg);
    }
#endif
    jointMapped=cb;
    auto prepare=[&](bool reconnect=false)->unsigned{
#ifdef HES_USB_DUAL_ROLE
        if(!roles.initialized){
            // A cold command recovery already selected the clock with
            // session-valid withdrawn. Never pulse its mux a second time.
            if(!board.parked && !board.start(hs243.repeater,true))return board.fault;
            roles.initialized=true;
        }else if(!roles.clearAddress())return 0xe6070000;
        // Rebuild the link while the gadget is parked. Never signal a
        // device session during an OTG/DisplayPort or detached handoff.
        if(!board.deviceSession(false))return 0xe6070001;
        bool keepParked=false;
        if(!reconnect){
            const unsigned state=hes_typec_state();
            const auto where=hesusb::roleOf(state);
            if(roles.epoch!=hesusb::generationOf(state)){
                roles.epoch=hesusb::generationOf(state);
                roles.usb2=false;
            }
            if(!roles.tune(!roles.usb2 && !hesusb::parkGadget(where)))
                return qmp.speedFailure();
            // A data role arriving during HS teardown needs a fresh
            // speed decision, not a queue on the old power-only path.
            keepParked=hesusb::parkGadget(where);
        }
        if(!roles.core.resetPeripheral())return board.fault?board.fault:
            (0xe6080100u|(roles.core.failure&255u));
        const auto active=hesusb::roleOf(hes_typec_state());
        if(keepParked || hesusb::parkGadget(active))return 0;
        return roles.core.startPeripheral()?0:0xe6080001;
#else
        auto map=[](unsigned pa,unsigned size){
            return reinterpret_cast<volatile uint32_t*>(ml_io_map(pa,size));
        };
        if(!reconnect){
            Reason146 observer{};
            unsigned rep=hesusb::Photo243::repeater(observer,map,sync);
            board=Stock{dwc,mux243,map(Stock::linkPage,4096),map(Stock::refPage,4096),
                map(Stock::hsPage,4096),map(Stock::eudPage,4096),
                {clockPage,phyDomain243,mux243,map(hesusb::Ss243::page,4096),
                 map(hesusb::Ss243::commonPage,4096)},runningPipe243,sync,delay243};
            if(!board.start(rep))return board.fault;
        }else{
            // The old EP0 address can survive a disconnect. Touch only the
            // stopped device, never re-run the PHY, clock or mux handoff.
            if(!board.powered() || !board.refsOn() || !board.laneReady() ||
               (dwc[449]&0xc0000000u) || !(dwc[451]&(1u<<22)) ||
               dwc[450] || dwc[456] || dwc[256] || dwc[257] || dwc[258] || dwc[259] ||
               (dwc[515]&0x400) || (dwc[519]&0x400) || (dwc[448]&7))return 0xe6070000;
            dwc[448]=dwc[448]&~0x3f8u;sync();
        }
        if(!board.idle())return 0xe6070000;
        dwc[449]=dwc[449]|0x40000000u;sync();
        for(unsigned i=0;i<100;i++){
            IOSleep(1);sync();
            if(!(dwc[449]&0x40000000u))return board.finishReset()?0:board.fault;
        }
        return 0xe6080000;
#endif
    };
    unsigned routes=0,stage=0;
    auto gate=hesufs::Apps193::observe([&](){
        stage=startup.observe(gr,attr,cb,handoff,sync,[](){return true;},routes,&local);
        if(stage!=0x57 || local.progress!=5)return;
        hesusb::EarlyUsb243<hesufs::XnuPages>::bootState=
            ((hes_frame_state&255)<<24)|((hes_frame_count&255)<<16)|((stage&255)<<8)|0xd9;
        auto device=[&](){return hesusb::EarlyUsb243<hesufs::XnuPages>::run(gr,attr,cb,dwc,
            handoff,exclusive,prepare,sync,[](unsigned us){
#ifdef HES_USB_DUAL_ROLE
                if(us==1000 || us==20000 || us==50000){IOSleep(us/1000);return true;}
#endif
                IODelay(us);return true;
            }
#ifdef HES_USB_DUAL_ROLE
            ,&board
#endif
            );};
#ifdef HES_USB_DUAL_ROLE
        handoffPhoto243=roles.work(device,exclusive);
#else
        handoffPhoto243=device();
#endif
    });
    if(gate!=hesufs::Apps193::checked || stage!=0x57)
        handoffPhoto243=0xe6090000u|(stage<<8)|gate;

    return handoffPhoto243;
}
static unsigned hesUsbExit=~0u;
#if defined(HES_PANEL) || defined(HES_DAILY_ROUTES)
static unsigned hesUsbBegan;
extern "C" unsigned hes_usb_state(){
    return __atomic_load_n(&hesUsbBegan,__ATOMIC_ACQUIRE)?
        __atomic_load_n(&hesUsbExit,__ATOMIC_ACQUIRE):~1u;
}
#endif
static void jointWorker(void *,wait_result_t){
#if defined(HES_PANEL) || defined(HES_DAILY_ROUTES)
    __atomic_store_n(&hesUsbBegan,1u,__ATOMIC_RELEASE);
#endif
    unsigned result=jointStart();
    __atomic_store_n(&hesUsbExit,result,__ATOMIC_RELEASE);
    IOLog("HES D9 USB %x\n",result);
    thread_terminate(current_thread());
}
