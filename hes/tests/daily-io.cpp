// Host-only test of the real daily work loop. No MMIO or device access.
#include <cassert>
#include <cstdio>
#include <cstring>
#include "../package/HesDaily.h"
#include "../daily/HesPanel.h"
static unsigned hes_panel_position,hes_panel_status,hes_panel_request;
static unsigned hes_panel_dark;
#define HES_PANEL_WAKE 1
static unsigned panelWakes;
extern "C" void hes_gpu_panel_wake(bool visible){
    if(visible){assert(!hes_panel_dark);++panelWakes;}
}
struct Win { void release(){assert(false);} };
struct MapWin { Win *map=nullptr;uintptr_t va=0; };
#ifdef HES_DCS_REPLAY
#include "hd224-replay.inc"
#else
struct HdBus {
    MapWin host{nullptr,1};
    bool runtime=true,ours=true,fault=false,pageOnly=false;
    unsigned sent=0,last=0;
    bool owned()const{return ours;}
    bool open(){return true;}
    unsigned read(unsigned off){return off==0x110?0x500:0;}
};
#endif
static bool testPon,ponDenied;
static unsigned ponDrops;
static bool mapMmio(MapWin &w,unsigned va,unsigned){assert(testPon);w.va=va;return true;}
static unsigned rd(uintptr_t va,unsigned reg){
    assert(testPon);
    if(va==0xc400000)return reg?1u:0x80000000u;
    if(va==0xc403000)return 0x80000013u;
    if(va==0xf165000)return 1;
    assert(va==0xc42a000);
    return 0;
}
static bool readPon(volatile uint32_t *,unsigned reg,uint8_t &v,bool *denied=nullptr){
    assert(testPon);
    if(reg==0x10){
        if(denied)*denied=ponDenied;
        if(ponDenied)return false;
        if(ponDrops){--ponDrops;return false;}
    }
    v=reg==4?1:reg==5?9:0;
    return true;
}
static bool hes_send_buttons(unsigned){return true;}
static unsigned hes_hid_was_paired(){return 1;}
static void hes_daily_start(){}
static bool hes_try_spmi(){return testPon;}
static void hes_leave_spmi(){}
static unsigned flips=1,te=0x214,Dsi[1]={};
static bool monitor=false;
static struct {bool live=true;} gDpu;
static unsigned defers,waits;
static void log3(const char *key,unsigned,unsigned,unsigned){
    if(!strcmp(key,"DBVDEFER"))++defers;
    if(!strcmp(key,"DBVWAIT"))++waits;
}
#ifndef HES_DCS_REPLAY
namespace hd224 {
struct Pending {
    unsigned bytes=0,dbv=0,since=0;
    bool pageReady=false,notIssued=false;
    enum Result {Waiting, Complete, Failed};
    Result finish(HdBus &b,unsigned){
        if(!b.ours)return Waiting;
        bytes=0;return b.fault?Failed:Complete;
    }
};
bool brightness(HdBus &b,unsigned x,bool *issued=nullptr,Pending * =nullptr,unsigned=0,bool=false){
    assert(b.ours && x<=0x3fff);
    if(issued)*issued=!b.pageOnly;
    if(b.pageOnly)return false;
    b.last=x;++b.sent;return !b.fault;
}
}
#endif
#include "../display/HesDailyIO.inc"
#ifndef HES_DCS_REPLAY
int main(){
    testPon=true;
    daily.started=true;
    daily.reconnect=1;
    ponDrops=3;
    for(unsigned t=1;t<=37;t+=12){daily.tick(t);assert(daily.online);}
    assert(!daily.keyFailures);
    ponDrops=4;
    for(unsigned t=49;t<=85;t+=12)daily.tick(t);
    assert(!daily.online && daily.reconnect==1085);
    daily.tick(1090);assert(daily.online && !daily.keyFailures);
    ponDenied=true;daily.tick(1102);
    assert(!daily.online && daily.reconnect==6102);
    ponDenied=testPon=false;
    daily=DailyIO{};
    daily.started=true;
    daily.online=true;
    daily.light.applied=0xa64;
    daily.bus.ours=false;
    // Last MqCR5H update was dropped after the busy interval.
    hes_panel_request=hes::fineCommand(1775,0);
    for(unsigned t=0;t<3200;t+=4)daily.tick(t);
    assert(defers==1 && !waits && daily.deferred && !daily.bus.sent && daily.light.dirty);
    unsigned held=daily.light.applied;
    daily.bus.ours=true;
    for(unsigned t=3200;t<4000;t+=4){
        daily.tick(t);
        assert(held>=daily.light.applied && held-daily.light.applied<=held/16);
        held=daily.light.applied;
    }
    assert(!daily.deferred && !daily.light.dirty && daily.bus.last==daily.light.target());
    // Newest target supersedes an older deferred request. No catch-up jump.
    daily.bus.ours=false;
    hes_panel_request=hes::fineCommand(800,0);
    for(unsigned t=4000;t<4900;t+=4)daily.tick(t);
    assert(daily.deferred);
    hes_panel_request=hes::fineCommand(3072,0);
    daily.bus.ours=true;
    for(unsigned t=4900;t<6000;t+=4){
        daily.tick(t);
        assert(held<=daily.light.applied && daily.light.applied-held<=held/16);
        held=daily.light.applied;
    }
    assert(!daily.light.dirty && daily.bus.last==daily.light.target() && daily.light.position==3072);
    // An attempted packet failure must never use the unsent-target path.
    daily.bus.fault=true;
    hes_panel_request=hes::fineCommand(2200,0);
    for(unsigned t=6000;t<6800;t+=4)daily.tick(t);
    assert(waits==1 && !daily.deferred && !daily.light.dirty);
    daily.bus.fault=false;daily.bus.ours=false;
    hes_panel_request=HesBlank;
    for(unsigned t=6800;t<7600;t+=4)daily.tick(t);
    assert(!daily.light.dark && !daily.deferred && !daily.light.dirty && !hes_panel_dark);
    daily.bus.ours=true;
    for(unsigned t=7600;t<8500;t+=4)daily.tick(t);
    assert(!daily.light.dirty && !hes_panel_dark);
    assert(!daily.light.automatic && !(hes_panel_status&HesAutomatic));
    // The retired control app and stale key requests must never re-enable ALS.
    const auto manualPosition=daily.light.position;
    daily.request(hes::Auto,8500);
    hes_panel_request=HesAutoOn;
    for(unsigned t=8500;t<13300;t+=4)daily.tick(t);
    assert(!daily.light.automatic && daily.light.position==manualPosition);
    hes_panel_request=hes::fineCommand(2048,0);
    for(unsigned t=13300;t<13800;t+=4)daily.tick(t);
    assert(daily.light.position==2048 && !daily.light.dirty);
    const unsigned afterSlider=daily.bus.sent;
    hes_panel_request=HesAutoOff;
    for(unsigned t=13800;t<22000;t+=4)daily.tick(t);
    assert(daily.bus.sent==afterSlider && daily.light.position==2048);
    hes_panel_request=hes::fineCommand(1744,0);
    for(unsigned t=22000;t<25000;t+=4)daily.tick(t);
    hes_panel_request=HesAutoOn;
    for(unsigned t=25000;t<29000;t+=4)daily.tick(t);
    assert(!(hes_panel_status&HesAutomatic) && !daily.light.automatic &&
           daily.light.position==1744 && daily.light.applied==daily.light.target());
    // MqCR5H: a lit screen with a busy command path must not keep consuming
    // new touches after a blank that never reached the panel.
    const auto visible=daily.light.applied;
    assert(visible && visible!=~0u);
    daily.bus.ours=false;
    unsigned written=daily.bus.sent;
    hes_panel_request=HesBlank;
    for(unsigned t=29000;t<30200;t+=4)daily.tick(t);
    assert(daily.bus.sent==written && !daily.light.dark && !hes_panel_dark);
    hes::DarkTouch touch;
    for(unsigned i=0;i<40;i++){
        assert(!touch.suppress(true,hes_panel_dark));
        assert(!touch.suppress(false,hes_panel_dark));
    }
    daily.bus.ours=true;
    daily.bus.pageOnly=true;
    hes_panel_request=HesBlank;
    for(unsigned t=30200;t<31400;t+=4)daily.tick(t);
    assert(!daily.blankIssued && !daily.light.dark && !hes_panel_dark);
    assert(daily.light.applied==visible);
    // A launched zero that times out could have turned the glass dark.
    // Keep HID blocked until a positive transfer actually completes.
    daily.bus.pageOnly=false;
    daily.bus.fault=true;
    hes_panel_request=HesBlank;
    for(unsigned t=31400;t<32100;t+=4)daily.tick(t);
    assert(!daily.light.dark && daily.blankIssued && hes_panel_dark && daily.light.dirty);
    auto due=daily.due;
    for(unsigned t=32100;t<32300;t+=4){
        assert(touch.suppress(true,hes_panel_dark));
        daily.tick(t);
        assert(daily.due==due && hes_panel_dark);
    }
    daily.bus.fault=false;
    for(unsigned t=32300;t<33700;t+=4)daily.tick(t);
    assert(!daily.blankIssued && !hes_panel_dark && daily.light.applied==visible);
    assert(touch.suppress(true,hes_panel_dark));
    assert(!touch.suppress(false,hes_panel_dark));
    assert(!touch.suppress(true,hes_panel_dark));
    // Real power-off and wake, with an intervening failed restore.
    const unsigned beforeWake=panelWakes;
    hes_panel_request=HesBlank;
    for(unsigned t=33700;t<34200;t+=4)daily.tick(t);
    assert(daily.light.dark && daily.blankIssued && hes_panel_dark && !daily.light.applied);
    for(unsigned t=34200;t<34500;t+=4){
        assert(touch.suppress(true,hes_panel_dark));
        daily.tick(t);assert(!!hes_panel_dark && daily.light.dark && !daily.light.applied);
    }
    daily.bus.ours=false;
    daily.request(hes::Wake,34500);
    for(unsigned t=34500;t<35600;t+=4){
        daily.tick(t);assert(hes_panel_dark);
    }
    assert(panelWakes==beforeWake);
    daily.bus.ours=true;
    for(unsigned t=35600;t<37000;t+=4)daily.tick(t);
    assert(!daily.light.dark && !daily.blankIssued && !hes_panel_dark && daily.light.applied==visible);
    assert(panelWakes==beforeWake+1);
    daily.pending.bytes=4;
    daily.bus.ours=false;
    hes_panel_request=HesBlank;
    for(unsigned t=37000;t<38000;t+=4)daily.tick(t);
    assert(!hes_panel_dark && !daily.light.dark && daily.pending.bytes==4);
    daily.bus.ours=true;
    daily.tick(38000);
    assert(!daily.pending.bytes);
    daily.pending.bytes=8;daily.pending.dbv=100;
    daily.tick(38020);
    assert(daily.light.applied==100 && daily.light.dirty);
    for(unsigned t=38040;t<39000;t+=4)daily.tick(t);
    assert(daily.light.applied==visible && !daily.light.dirty);
    assert(panelWakes==beforeWake+1);
    puts("HES lit touch recovery, rejected blank, delayed zero, dark touches and key restore OK");
    puts("HES system slider, manual-only mode and stale ALS command rejection OK");
    puts("HES native brightness busy, resume, supersede, DCS failure and wake recovery OK");
}

#endif
