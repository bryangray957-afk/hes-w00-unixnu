"""Exercise the HES instrumentation in the generated Adreno dispatch and USB slot."""
import os
from pathlib import Path
from runpy import run_path
import subprocess
import tempfile

root=Path(__file__).resolve().parents[2]
observe=run_path(str(root/'hes/gpu/ws_activity.py'))['observe']
original=(root/'upstream/drivers/Adreno740/NativeAdrenoPublish.cpp').read_text()
src=observe(original)
daily=run_path(str(root/'hes/gpu/client_lifetime.py'))['lifetime'](src)
assert daily.index('const bool gl=owningTask') < daily.index('connection=new AGXDeviceUserClient')
assert 'nativeAdrenoMailboxPoller' not in daily and 'gMailboxOwner' not in daily
usb=(root/'hes/usb/cb3_243.h').read_text()
board=(root/'hes/package/HesTouchBoard.cpp').read_text()
patch=(root/'hes/patches/xnu/hes-desktop-watchdog.patch').read_text()

def extract(text,start,end):
    pos=text.index(start)
    return text[pos:text.index(end,pos)]

def added(start,end):
    return '\n'.join(line[1:] for line in extract(patch,start,end).splitlines() if line.startswith('+'))

def touch_slot(mode):
    flags=['#undef HES_TOUCH_GPI', '#undef HES_TOUCH_DIAG',
           '#undef HES_TOUCH_STABILITY', '#undef HES_HID_QUEUE_DIAG', '#undef HES_TOUCH_QUIET_START']
    if mode:
        flags.append('#define HES_TOUCH_GPI 1')
    if mode>=2:
        flags.append('#define HES_TOUCH_DIAG 1')
    if mode==4:
        flags.append('#define HES_TOUCH_QUIET_START 1')
    if mode>=3:
        flags.extend(['#define HES_TOUCH_STABILITY 1','#define HES_HID_QUEUE_DIAG 1'])
    return '\n'.join(flags)+'\nvoid checkTouch'+str(mode)+r'''(unsigned delivered,bool panicking){
    unsigned hes_gui_events=0x3007,hes_diag_contacts=23,hes_diag_touch[5]={2,1,18,4,0};
#ifdef HES_TOUCH_GPI
    // Mutate every source after FB and change the base on the next cycle.
    const unsigned base=(delivered/128)*1000;
    const unsigned offset=base+((delivered&127)==36 && !panicking?0:100);
    unsigned hes_touch_path[7]={7+offset,73,5,4,3,2,1};
    static unsigned touchPath[7];
#ifdef HES_TOUCH_DIAG
    unsigned hes_touch_live[7]={90+offset,40+offset,2+offset,31+offset,7+offset,20+offset,19+offset};
    static unsigned touchLive[7];
#ifdef HES_TOUCH_STABILITY
    unsigned hes_touch_stability[7]={1+offset,2,3,4,5,6,7};
    static unsigned touchStability[7];
#ifdef HES_TOUCH_QUIET_START
    unsigned hes_touch_quiet[7]={11+offset,12,13,14,15,16,17};
    static unsigned touchQuiet[7];
#endif
    auto hes_hid_queue_snapshot=[&](unsigned *out){
        if(base)return false;
        for(unsigned i=0;i<7;i++)out[i]=i+1;
        return true;
    };
#endif
#endif
#endif
    unsigned live[10]={0xda000243,delivered,456};
    if(false){
''' + extract(usb,'                    }else if(!panicking && (delivered&127)==36){',
              '                    }else if(!panicking && (delivered&127)==20){') + r'''
    }
    assert(live[1]==delivered && live[2]==456);
#ifdef HES_TOUCH_GPI
    if(!panicking && (delivered&127)==37){
        unsigned expected[]={7+base,73,5,4,3,2,1};
        assert(live[0]==0xdf000243);
        for(unsigned j=0;j<7;j++)assert(live[3+j]==expected[j]);
        return;
    }
#ifdef HES_TOUCH_DIAG
    if(!panicking && (delivered&127)==38){
        unsigned expected[]={90,40,2,31,7,20,19};
        assert(live[0]==0xdc000243);
        for(unsigned j=0;j<7;j++)assert(live[3+j]==expected[j]+base);
        return;
    }
#ifdef HES_TOUCH_STABILITY
    if(!panicking && (delivered&127)==39){
        assert(live[0]==0xd6000243 && live[3]==1+base);
        for(unsigned j=1;j<7;j++)assert(live[3+j]==j+1);
        return;
    }
#ifdef HES_TOUCH_QUIET_START
    if(!panicking && (delivered&127)==41){
        assert(live[0]==0xd5000243 && live[3]==11+base);
        for(unsigned j=1;j<7;j++)assert(live[3+j]==11+j);
        return;
    }
#endif
    if(!panicking && delivered==43){
        assert(live[0]==0xd7000243);
        for(unsigned j=0;j<7;j++)assert(live[3+j]==j+1);
        return;
    }
#endif
#endif
#endif
    bool send=!panicking && (delivered&127)==36;
    assert(live[0]==(send?0xfb000243u:0xda000243u));
    unsigned expected[]={0xa1003007u|(''' + ('hes_touch_stage' if mode else '0u') + r'''<<16),23,2,1,18,4,0};
    for(unsigned j=0;j<7;j++)assert(live[3+j]==(send?expected[j]:0));
}
'''

assert src.index('hesWSCount(0)')<src.index('hesWSCount(1)')<src.index('hesWSCount(2)')
assert src.count('hesWSCount(')==8
try:
    observe(original.replace('lockTimed(lockWait);','lockOther(lockWait);'))
except ValueError:pass
else:raise AssertionError('missing lock site silently accepted')

code=r'''
#include <thread>
#include <cassert>
#include <cstring>
#include <atomic>
#include <cstdint>
#include <csignal>
#include <cstdio>
#include "HesTouchStage.h"
#define XNU_TARGET_OS_OSX 1
''' + touch_slot(0) + extract(board,'unsigned hes_touch_stage=', '// Expose coarse milestones') + \
    extract(board,'static void touchStage(', 'struct Window {') + touch_slot(1) + touch_slot(2) + touch_slot(3) + touch_slot(4) + r'''
void checkTouchStage(){
    for(unsigned i=36;i<=38;i++){
        checkTouch1(i,false);checkTouch2(i,false);
    }
}
void testTouch(){
    assert(hes_touch_stage==1);
    checkTouchStage();
    unsigned n=1;
    for(auto stage:{TouchStage::Starting,TouchStage::WaitDesktop,TouchStage::WaitSubmit,
                    TouchStage::HidInit,TouchStage::ControllerInit,TouchStage::Reading,
                    TouchStage::FirstFrame,TouchStage::Baseline}){
        touchStage(stage);
        assert(hes_touch_stage==++n);
        checkTouchStage();
        touchStopped();
        assert(hes_touch_stage==(n|0x80u));
        checkTouchStage();
    }
    for(unsigned i=0;i<256;i++){
        checkTouch0(i,false);checkTouch0(i,true);
        checkTouch1(i,false);checkTouch1(i,true);
        checkTouch2(i,false);checkTouch2(i,true);
        checkTouch3(i,false);checkTouch3(i,true);
        checkTouch4(i,false);checkTouch4(i,true);
    }
}
''' + added('+unsigned hes_ws_bsd', ' void hes_record') + r'''
unsigned hes_ws_count;
struct Reason {unsigned osr_namespace; uint64_t osr_code;};
constexpr unsigned OS_REASON_WATCHDOG=20;
void observeExit(int rv,Reason *exit_reason){
''' + added('+	/* Count once before', ' 	if (proc_getpid') + r'''
}
void observeBSD(const char *child_name,int pid,int code){
''' + extract(patch,'	if (!strcmp(child_name, "WindowServer")) {','+		/* Count this') + \
    added('+		/* Count this',' 		if (code == SYS_mmap') + r'''
    }
}
void checkDesktop(unsigned delivered,bool panicking,bool active){
    unsigned live[10]={0xda000243,123,456};
    if(false){
''' + extract(usb,'                    }else if(!panicking && (delivered&127)==13 &&',
              '                    }else if(!panicking && (delivered&127)==88 &&') + r'''
    }
    bool send=active && !panicking && (delivered&127)==13;
    assert(live[0]==(send?0xfd000243u:0xda000243u) && live[1]==123 && live[2]==456);
    unsigned expected[]={hes_ws_bsd[0],hes_ws_bsd[1],hes_ws_bsd[2],hes_ws_bsd[3],
                         hes_ws_count,hes_watchdog_exits[0],hes_watchdog_exits[1]};
    for(unsigned j=0;j<7;j++)assert(live[3+j]==(send?expected[j]:0));
}
void testDesktop(){
    Reason wd{20,0x3e9},other{20,0x1000003e9ULL},jetsam{1,9};
    observeBSD("Dock",555,478);
    observeExit(SIGKILL,nullptr);
    observeExit(SIGKILL,&jetsam);
    observeExit(SIGABRT,&wd);
    checkDesktop(13,false,false);
    observeExit(SIGKILL,&wd);
    checkDesktop(13,false,true);
    observeExit(SIGKILL,&other);
    observeBSD("WindowServer",58,1);
    observeBSD("WindowServer",58,2);
    hes_ws_count=1;
    observeBSD("WindowServer",86,375);
    assert(hes_ws_bsd[0]==86 && hes_ws_bsd[1]==2 && hes_ws_bsd[2]==3 && hes_ws_bsd[3]==375);
    assert(hes_watchdog_exits[0]==1 && hes_watchdog_exits[1]==1);
    for(unsigned i=0;i<256;i++){
        checkDesktop(i,false,true);
        checkDesktop(i,true,true);
    }
}
''' + src[:src.index('\n}',src.index('static inline void hesWSCount'))+2] + r'''
unsigned hes_ws_activity[7]{};
std::atomic<unsigned> reports{},ok{},errors{};
void hes_record(const char *){reports++;}
void hes_ws_submit_observed(unsigned status){if(status)errors++;else ok++;}
''' + extract(src,'#if defined(XNU_TARGET_OS_OSX) && XNU_TARGET_OS_OSX\nstatic constexpr char kRenderServer',
              'extern "C" volatile uint32_t native_adreno_table_switches') + r'''
enum {NativeAdrenoMethodWaitFence,NativeAdrenoMethodSubmit,NativeAdrenoMethodSubmitManifest,
      NativeAdrenoMethodSubmitManifestFlex,NativeAdrenoMethodBoFree,NativeAdrenoMethodBoAlloc,
      NativeAdrenoMethodBoMap,NativeAdrenoHandoffBase=10,
      NativeAdrenoHandoffLast=11};
using IOReturn=int;
unsigned current_task(){return 1;}
int native_gop_handoff_call(unsigned,unsigned,int,int,int,int){return -13;}
void lockTimed(int){}
void unlockTimed(int){}
void absolutetime_to_nanoseconds(uint64_t t,uint64_t *ns){*ns=t;}
struct Client {
    bool kernel_;
    const char name_[32];
    bool hesGui_=false;
    unsigned hesGuiCount_=0;
    int pid_=502;
    unsigned hesSeen_=0;
    int run(unsigned method,unsigned status){
        auto connection=this;
        uint64_t dispatched=30000000000ULL;
        int lockWait=0,input=0,input_size=0,output=0,output_size=0;
''' + extract(src,'    if(method>=NativeAdrenoHandoffBase','    if(method==NativeAdrenoExportMethod)') + \
    extract(src,'    const bool is_submit=(method==NativeAdrenoMethodSubmit','    native_adreno_metal_diag.inflight=method+1;') + r'''
        if(method!=NativeAdrenoMethodWaitFence){
''' + extract(src,'        const bool freeing=method==NativeAdrenoMethodBoFree;','        locked=mach_absolute_time();') + r'''
            (void)freeing;
''' + extract(src,'        unlockTimed(lockWait);\n        if(hesWS && is_submit)','        if(is_submit &&\n') + r'''
        }
''' + extract(src,'    if(hesWS && is_submit)hesWSCount(2);','    native_adreno_metal_diag.last_status=uint32_t(status);') + r'''
        return int(status);
    }
};
void checkPresent(unsigned delivered,bool panicking){
    unsigned hes_present_counts[7]={101,80,39,6,35,8,129};
    unsigned live[10]={0xda000243,123,456};
    if(false){
''' + extract(usb,'                    }else if(!panicking && (delivered&127)==52){','                    }else if(!panicking && (delivered&127)==36){') + r'''
    }
    bool send=!panicking && (delivered&127)==52;
    assert(live[0]==(send?0xfc000243u:0xda000243u) && live[1]==123 && live[2]==456);
    for(unsigned j=0;j<7;j++)assert(live[3+j]==(send?hes_present_counts[j]:0));
}
void checkPrime(unsigned delivered,bool panicking,unsigned seq){
    struct {unsigned primeLog[7],primeSeq;} hesPerf={{1,2,3,4,5,6,7},seq};
    unsigned live[10]={0xda000243,123,456};
    if(false){
''' + extract(usb,'                    }else if(!panicking && (delivered&127)==20){','                    }else if(!panicking && (delivered&127)==100){') + r'''
    }
    bool send=!panicking && !(seq&1) && (delivered&127)==20;
    assert(live[0]==(send?0xfa000243u:0xda000243u) && live[1]==123 && live[2]==456);
    for(unsigned j=0;j<7;j++)assert(live[3+j]==(send?j+1:0));
}
static unsigned clockReads;
static bool clockReady;
static bool hes_clock_sample(unsigned *out){
    ++clockReads;
    if(!clockReady)return false;
    for(unsigned j=0;j<7;j++)out[j]=100+j;
    return true;
}
void checkSlot(unsigned delivered,bool panicking,bool expected){
    unsigned live[10]={0,123,456};
    bool display=false;
    unsigned before=clockReads;
    bool readClock=false;
#ifdef HES_DPU
    unsigned hes_dpu_counts[7]={51,43,2,12,11,1,0};
    display=!panicking && (delivered&127)==14;
    readClock=!panicking && (delivered&127)==15;
#endif
    if(false){
''' + extract(usb,'                    }else if(!panicking && (delivered&127)==12){','#ifdef HES_STORE_PROBE') + r'''
    }
    assert(clockReads==before+readClock && live[1]==123 && live[2]==456);
    if(readClock && clockReady){
        assert(live[0]==0xff000243u);
        for(unsigned j=0;j<7;j++)assert(live[3+j]==100+j);
        return;
    }
    assert(live[0]==(expected?0xf9000243u:display?0xfe000243u:0u));
#ifdef HES_DPU
    if(display){
        for(unsigned j=0;j<7;j++)assert(live[3+j]==hes_dpu_counts[j]);
        return;
    }
#endif
    for(unsigned j=0;j<7;j++)assert(live[3+j]==(expected?hes_ws_activity[j]:0));
}
namespace Lifetime {
enum {NativeAdrenoGlSurfaceOpenType0=0,NativeAdrenoGlSurfaceOpenType2=0x20,
      NativeAdrenoPluginOpenType=0x4147,NativeAdrenoHandoffOpenType=0x4148,
      kIOReturnUnsupported=1,kIOReturnNotReady=2,kernel_task=0,gIOServicePlane=0};
struct Provider {
    unsigned children=0,allocs=0;
    unsigned getChildCount(int){return children;}
} gpu;
struct Connection {
    bool attached=false,started=false;
    int fail;
    bool attach(Provider *p){
        ++p->allocs;
        if(fail==1)return false;
        ++p->children;
        return attached=true;
    }
    bool start(Provider *){return started=fail!=2;}
    void stop(Provider *){assert(started);started=false;}
    void detach(Provider *p){assert(attached && !started);--p->children;attached=false;}
    void release(){assert(!attached && !started);}
};
struct {unsigned foreign_opens,foreign_type,attach_status;} native_adreno_metal_diag;
void hes_record(const char *){}
void hes_health_event(unsigned,unsigned,unsigned,unsigned){}
int probe(unsigned type,int fail,int owningTask=1){
    auto *provider=&gpu;
''' + extract(daily,'    const bool gl=owningTask','    shiftName(native_adreno_metal_diag.opener);') + r'''
    Connection client{false,false,fail};
    auto *connection=&client;
''' + extract(daily,'    unsigned attach_state=0;', '    const uint32_t macf=') + r'''
    const bool refusal=fail==3;
''' + extract(daily,'    if(refusal) {','        native_adreno_metal_diag.busy=') + r'''
        return 3;
    }
    connection->stop(provider);connection->detach(provider);connection->release();
    return 0;
}
void check(){
    for(int i=0;i<4096;++i)assert(probe(1u+(unsigned(i)<<16),0)==1);
    assert(probe(0,0,kernel_task)==1 && !gpu.allocs && !gpu.children);
    for(unsigned type:{0u,0x20u,0x4147u,0x4148u}){
        for(int fail=0;fail<4;++fail){
            assert(probe(type,fail)==(fail==0?0:fail==3?3:2));
            assert(!gpu.children);
        }
    }
}
}
int main(){
    Lifetime::check();
    testTouch();
    testDesktop();
    for(unsigned i=0;i<4;i++){
        HesWsResource ignored(false,i),other(true,4);
        assert(!hes_ws_resources[i]);
        HesWsResource outer(true,i);
        {
            HesWsResource inner(true,i);
            assert(hes_ws_resources[i]==2);
        }
        assert(hes_ws_resources[i]==1);
    }
    for(auto count:hes_ws_resources)assert(!count);
    Client ws{false,"WindowServer"},app{false,"Dock"},kernel{true,"WindowServer"};
    auto run=[](Client *c){
        for(unsigned i=0;i<2000;i++){
            assert(c->run(1+i%3,i%2)==int(i%2));
            assert(c->run(0,1)==1);
            assert(c->run(10,1)==-13);
            assert(c->run(4,0)==0);
        }
    };
    std::thread a(run,&app),k(run,&kernel),w(run,&ws),v(run,&ws);
    a.join();k.join();w.join();v.join();
    assert(ws.hesSeen_==3 && !app.hesSeen_ && !kernel.hesSeen_);
    for(auto count:hes_ws_resources)assert(!count);
    assert(ok==2000 && errors==2000 && reports==2);
    Client wall{false,"WallpaperAgent",true};
    assert(wall.run(1,1)==1 && wall.run(4,0)==0 && reports==2);
    for(unsigned i=0;i<2048;i++)assert(wall.run(1,0)==0);
    assert(wall.hesGuiCount_==2048 && reports==5);
    for(auto value:hes_ws_activity)assert(value==4000);
    for(unsigned i=0;i<256;i++){
        checkPresent(i,false);checkPresent(i,true);
        checkPrime(i,false,2);checkPrime(i,false,3);checkPrime(i,true,2);
        for(bool ready:{false,true}){
            clockReady=ready;
            checkSlot(i,false,(i&127)==12);
            checkSlot(i,true,false);
        }
    }
}
'''
with tempfile.TemporaryDirectory() as tmp:
    exe=Path(tmp)/'activity'
    for flags in ([], ['-DHES_DPU']):
        subprocess.run([os.environ.get('CXX','clang++'),'-std=c++17','-fsanitize=address,undefined',
                        '-I',root/'hes/package',*flags,'-x','c++','-','-o',exe],check=True,input=code,text=True)
        subprocess.run([exe],check=True)
print('4096 rejected GPU opens without allocation, client cleanup, WS activity, watchdog and USB slots OK')
