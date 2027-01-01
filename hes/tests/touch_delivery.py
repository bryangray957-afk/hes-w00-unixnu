"""Exercise the HES producer and the generated Sheng digitizer in one process."""
import os
from pathlib import Path
import runpy
import subprocess
import sys
import tempfile

root = Path(__file__).resolve().parents[2]
if len(sys.argv) == 2:
    src = Path(sys.argv[1]).read_text()
else:
    make = runpy.run_path(str(root/'hes/package/build_goodix.py'))['hid_source']
    src = make((root/'ShengHidInput/NativeHidInput.cpp').read_text())
board = (root/'hes/package/HesInput.cpp').read_text()
keys=board.split('extern "C" bool hes_start_input() {',1)[1].split('auto s=native_hid_input_allocate()',1)[0]
assert 'auto s=native_hid_power_key_allocate()' in keys
assert 'auto s=native_hid_touch_allocate()' in board
assert 'withBytes(powerKeyDescriptor,sizeof powerKeyDescriptor' in src
assert 'native_buttons_set_sink(&NativeHidInput::buttonsNotify,this)' in src
producer = board[board.index('extern "C" bool hes_touch_frame('):board.index('extern "C" bool hes_start_input() {')]
publish = src[src.index('    static bool touchPublished('):src.index('    bool powerKeyOnly=')]
contact = src[src.index('    uint32_t lastSeq='):src.index('    // The button driver')]
tick = src[src.index('    static void tick('):src.index('        native_hid_live_checkpoint(self);', src.index('    static void tick('))]
# The split digitizer returns before the keyboard path of tick.
assert 'if(self->touchOnly)' in tick
reserved = 'hes_hid_wire_ids(report,slot);' in contact
wire = ''
if reserved:
    begin = src.index('extern "C" __attribute__((noinline)) void hes_hid_wire_ids(')
    wire = src[begin:src.index('\n}',begin)+2]
test = r"""
#include <cassert>
#include <cstring>
#include <cstdio>
#include <cstdint>
#include "HesBoard.h"
#include "HesTouchFilter.h"
#include "TouchLid.h"
#ifdef HES_DAILY
#include "HesDaily.h"
unsigned hes_panel_dark;
#endif
unsigned hes_touch_path[7];
#ifdef HES_TOUCH_DIAG
unsigned hes_touch_live[7];
#endif
using IOReturn=int;
constexpr int kIOReturnSuccess=0,kIOReturnNoMemory=-2,kIODirectionNone=0;
constexpr int TOUCH_FINGERS=10;
""" + wire + ('\nconstexpr unsigned wireBase=1;\n' if reserved else '\nconstexpr unsigned wireBase=0;\n') + r"""
struct OSObject {virtual ~OSObject()=default;};
struct IOService : OSObject {
    IOService *parent=nullptr;
    IOService *getProvider(){return parent;}
};
struct IONotifier {};
struct IOTimerEventSource {
    unsigned delay=0;
    void setTimeoutMS(unsigned ms){delay=ms;}
};
struct Loop {
    template<class Fn> void runAction(Fn fn,OSObject *p){fn(p,nullptr,nullptr,nullptr,nullptr);}
};
#define OSDynamicCast(T,x) dynamic_cast<T *>(x)
#define OSSafeReleaseNULL(x) do{delete (x); (x)=nullptr;}while(0)
struct IOBufferMemoryDescriptor {
    unsigned char bytes[62];
    static auto withBytes(const void *p,size_t n,int){
        auto b=new IOBufferMemoryDescriptor;
        assert(n==sizeof(b->bytes));
        memcpy(b->bytes,p,n);
        return b;
    }
};
namespace edge { unsigned native_touch_hid_multi[3]; }
volatile uint32_t native_touch_seq,native_touch_count,native_touch_hid_reports;
volatile int native_touch_ids[12],native_touch_xs[12],native_touch_ys[12];
uint64_t clockNs=0;
uint64_t mach_absolute_time(){return clockNs;}
void absolutetime_to_nanoseconds(uint64_t ns,uint64_t *out){*out=ns;}
unsigned paired,acceptedSeq,idleLiftSeq;
void hes_hid_idle_lift(unsigned seq){idleLiftSeq=seq;}
bool input=true;
void native_hid_live_checkpoint(IOService *){paired=1;}
unsigned hes_hid_was_paired(){return paired;}
void hes_hid_report(unsigned was,unsigned n,unsigned slots,int rc,unsigned seq){
    assert(was==paired && n<=slots && slots<=10 && slots);
    if(was && !rc)acceptedSeq=seq;
}
void native_hid_input_observed(int stage,int){assert(stage==6);}
void hes_record(const char *){}
#define HES_INTERACTIVE_CPU 1
static unsigned starts;
void hes_cpu_hint(bool touch,unsigned gpu){assert(touch && !gpu);++starts;}
struct NativeHidInput : IOService {
    Loop loop;
    Loop *inputLoop=&loop;
    IOTimerEventSource timerObject;
    IOTimerEventSource *timer=&timerObject;
    bool touchOnly=true,ready=false,fail=false;
    unsigned calls=0,replays=0,lastNotify=0;
    unsigned char last[62]{};
    bool hasEventDriverCached(){return ready;}
    int submitReport(IOBufferMemoryDescriptor *p){
        ++calls;
        if(fail)return -1;
        memcpy(last,p->bytes,sizeof(last));
        return 0;
    }
""" + publish + contact + tick + r"""
        assert(false);
    }
    bool send(){
#ifdef HES_TOUCH_DIAG
        assert(hes_touch_live[5]==hes_touch_live[6]+1);
#endif
        if(lastNotify==native_touch_seq)++replays;
        lastNotify=native_touch_seq;
        touchNotify(this);
        return true;
    }
    void attach(bool own=true){
        IOService iface,driver;
        iface.parent=own?this:nullptr;
        driver.parent=&iface;
        ready=own;
        assert(touchPublished(this,nullptr,&driver,nullptr));
    }
    void expire(){
        if(!timer->delay)return;
        clockNs+=timer->delay*1000000ull;
        timer->delay=0;
        tick(this,timer);
    }
} touch;
""" + producer + r"""
int main(){
    HesFinger f[2]={{0,23039,36863},{1,0,0}};
    auto push=[&](unsigned n){
        clockNs+=10000000;
        assert(hes_touch_frame(f,n));
#ifdef HES_TOUCH_DIAG
        assert(hes_touch_live[5]==hes_touch_live[6]);
        assert(hes_touch_live[6]==native_touch_seq/2+touch.replays);
#endif
    };
    // A short pre-attach tap has already ended. Never replay its down.
    push(1);push(0);
    assert(hes_touch_path[5]==1 && hes_touch_path[6]==1);
    touch.attach(false);touch.expire();
    assert(!paired && !touch.calls && !starts);
    touch.attach();touch.expire();
    assert(paired && !touch.calls);
    // The panel no longer sends frames for a stationary contact.
    touch.ready=false;paired=0;
    push(1);
    assert(!touch.calls);
    touch.attach();
    assert(touch.calls==0); // no synchronous HID I/O in the registry callback
    touch.expire();
    if(touch.calls!=1) {
        fprintf(stderr,"missed stationary contact after late digitizer attachment\n");
        return 1;
    }
    assert(touch.last[0]==3 && touch.last[1]==3 && touch.last[2]==wireBase && touch.last[61]==1);
    assert(touch.last[3]==255 && touch.last[4]==127 && touch.last[5]==255 && touch.last[6]==127);
    assert(acceptedSeq==native_touch_seq);
    assert(hes_touch_path[5]==2 && hes_touch_path[6]==2); // both notified before attachment
    touch.attach();touch.expire();push(1);
    assert(touch.calls==1);
    touch.fail=true;
    push(0);
    assert(touch.calls==2 && touch.touchRetry && touch.prevIds[0]==0);
    touch.fail=false;
    touch.expire();
    assert(touch.calls==3 && touch.last[1]==2 && touch.last[2]==wireBase && touch.prevIds[0]==-1);
    assert(!touch.touchRetry && acceptedSeq==native_touch_seq);
    // Release supersedes a failed down before its pending timer fires.
    touch.fail=true;push(1);touch.fail=false;push(0);touch.expire();
    assert(touch.calls==4 && !touch.touchRetry && touch.prevIds[0]==-1);
    push(2);assert(touch.calls==5 && touch.last[61]==2);
    assert(hes_touch_path[5]==4 && hes_touch_path[6]==4); // one failed down, one synchronous ACK
    push(1);assert(touch.calls==6 && touch.last[61]==2);
    assert(touch.last[1]==2 && touch.last[2]==1+wireBase && touch.last[7]==3 && touch.last[8]==wireBase);
    push(0);assert(touch.calls==7 && touch.last[1]==2);
    for(unsigned i=0;i<1000;i++)push(0);
    assert(touch.calls==7 && !touch.touchRetry);
    auto before=starts;push(1);assert(starts==before+1);touch.fail=true;push(0);
    assert(touch.timer->delay==8);
    const unsigned delays[]={16,32,64,128,1000,1000};
    for(unsigned delay:delays){
        touch.expire();assert(touch.touchRetry && touch.timer->delay==delay);
    }
    touch.fail=false;touch.expire();
    assert(!touch.touchRetry && !touch.timer->delay && touch.prevIds[0]==-1);
#ifdef HES_TOUCH_DIAG
    assert(hes_touch_live[5]==11 && hes_touch_live[6]==11);
    for(unsigned i=0;i<5;i++)assert(!hes_touch_live[i]);
#endif
#ifdef HES_DAILY
    // Fail a lift, then re-use the same ID before the HID retry timer.
    // The old up must be delivered before the following down, without
    // changing the sequence number to retrigger a completed timer.
    push(1);touch.fail=true;push(0);
    const auto lift=native_touch_seq,failed=touch.calls;
    assert(native_touch_count==0 && acceptedSeq!=lift);
    push(1);assert(native_touch_seq==lift && !native_touch_count && touch.calls==failed+1);
    touch.fail=false;clockNs+=20000000;push(1);
    assert(touch.calls==failed+3 && native_touch_seq==lift+2 && touch.last[1]==3);
    push(0);assert(!touch.touchRetry && acceptedSeq==native_touch_seq);
    const auto sent=touch.calls;
    hes_panel_dark=1;
    push(1);assert(touch.calls==sent);
    for(unsigned i=0;i<180;i++)push(1);
    assert(hes_panel_dark && touch.calls==sent);
    hes_panel_dark=0;push(1);push(0);assert(touch.calls==sent);
    push(1);assert(touch.calls==sent+1 && touch.last[1]==3);
    hes_panel_dark=1;push(1);push(0);
    assert(touch.calls==sent+2 && touch.last[1]==2);
    hes_panel_dark=0;
    push(1);push(0);
    assert(touch.calls==sent+4 && !touch.touchRetry);
    puts("HES dark touches ignored, held press suppressed, lit tap and dark lift OK");
#endif
}
"""
if 'unsigned retryRound=' not in src:
    assert 'if(self->touchRetry)source->setTimeoutMS(1000);' in tick
    test=test.replace('{16,32,64,128,1000,1000}', '{1000,1000}')
with tempfile.TemporaryDirectory() as tmp:
    exe = Path(tmp)/'delivery'
    for flags in ([],['-DHES_TOUCH_DIAG=1'],['-DHES_TOUCH_DIAG=1','-DHES_DAILY=1']):
        subprocess.run([os.environ.get('CXX','clang++'),'-std=c++17','-fsanitize=address,undefined','-fno-sanitize-recover=all',
                        '-Ihes/package','-Isheng/package','-Iiceland/package/touch','-DHES_GOODIX=1',
                        *flags,'-x','c++','-','-o',exe],input=test,text=True,cwd=root,check=True)
        subprocess.run([exe],check=True)
print('HES producer → Sheng HID late attach, stale tap, retries, mapped axes, mixed lift and idle OK')

# The old 20 ms guard can count a bridged blank towards a new press.
# Send four real observations plus two blanks at 7 ms per scan. Include
# the actual HES publisher, touch filter and generated HID report writer.
decoder = (root/'hes/package/HesGoodix.cpp').read_text()
qualify = decoder[decoder.index('void hes::Goodix::qualify('):decoder.index('bool hes::Goodix::configure(')]
counts = decoder[decoder.index('#ifdef HES_TOUCH_STABILITY'):decoder.index('extern "C" void hes_goodix_sleep')]
burst = test.split('int main(){')[0] + '\n#include "HesGoodix.h"\n' + counts + qualify + r"""
int main(){
    touch.attach();
    hes::Goodix g{};
    auto scan=[&](unsigned n,unsigned x=1000){
        clockNs+=7000000;
#ifdef HES_TOUCH_TRACK
        g.drag.now=clockNs;
#endif
        HesFinger raw[10]={{0,x,1000}};
        g.active=n;
        g.qualify(raw,&n);
        assert(hes_touch_frame(raw,n));
    };
#ifdef HES_TOUCH_TRACK
    // One scattered point every 84 ms, then occasional two-scan ghosts.
    for(unsigned j=0;j<30;j++){
        scan(1);if(j>=3)scan(1);
        for(unsigned k=0;k<11;k++)scan(0);
    }
    assert(!touch.calls && g.noisy && g.drag.strictUntil>clockNs);
    for(unsigned j=0;j<5;j++)scan(1);
    assert(touch.calls==1);
    scan(0);scan(0);assert(touch.calls==2);
    for(unsigned j=0;j<160;j++)scan(0);
    assert(!g.noisy);
    touch.calls=0;
#endif
    for(unsigned j=0;j<20;j++){scan(1);scan(0);}
    assert(!touch.calls);
    for(unsigned j=0;j<100;j++){
        for(unsigned k=0;k<4;k++)scan(1);
        scan(0);scan(0);
    }
#ifdef HES_TOUCH_STABILITY
    assert(!touch.calls && g.noisy);
#else
    assert(touch.calls==200);
#endif
    printf("100 synthetic four-scan bursts: %u HID submissions\n",touch.calls);
    auto before=touch.calls;
    for(unsigned j=0;j<14;j++)scan(1,1000+64*j);
    assert(touch.calls>before && touch.last[1]==3);
    scan(0); // A bridged scan may publish the last paced move.
    assert(touch.last[1]==3);
    before=touch.calls;
    scan(0);
    assert(touch.calls==before+1 && touch.last[1]==2);
    before=touch.calls;
    for(unsigned j=0;j<200;j++)scan(0);
    touch.expire();
    assert(touch.calls==before && !touch.touchRetry && touch.prevIds[0]==-1);
    scan(1);scan(1);
    assert(touch.calls==before+1 && touch.last[1]==3);
    scan(0);scan(0);
    assert(touch.calls==before+2 && touch.last[1]==2);
}
"""
with tempfile.TemporaryDirectory() as tmp:
    exe=Path(tmp)/'burst'
    for flags in ([], ['-DHES_TOUCH_STABILITY=1'],
                  ['-DHES_TOUCH_STABILITY=1','-DHES_TOUCH_QUIET_START=1','-DHES_DRAG_GUARD=1','-DHES_TOUCH_TRACK=1']):
        subprocess.run([os.environ.get('CXX','clang++'),'-std=c++17','-fsanitize=address,undefined','-fno-sanitize-recover=all',
                        '-Ihes/package','-Isheng/package','-Iiceland/package/touch','-DHES_GOODIX=1',
                        '-DHES_TOUCH_DIAG=1',*flags,'-x','c++','-','-o',exe],
                       input=burst,text=True,cwd=root,check=True)
        subprocess.run([exe],check=True)

# Test the actual generated 62-byte touch screen report, including ID order
# changes, selective releases and Iceland's common-mode flood cutoff.
multi = test.split('int main(){')[0] + r"""
int main(){
    touch.attach();touch.expire();
    HesFinger f[10];
    for(unsigned i=0;i<10;i++)f[i]={i,1600+i*1900,3200+i*2000};
    auto send=[&](unsigned n,unsigned down,unsigned up){
        clockNs+=10000000;
        unsigned before=touch.calls;
        assert(hes_touch_frame(f,n));
        assert(touch.calls==before+1);
        unsigned seen=0,lift=0;
        assert(touch.last[61]<=10);
        for(unsigned i=0;i<touch.last[61];i++){
            auto p=touch.last+1+6*i;
            assert(p[1]>=wireBase && p[1]<10+wireBase && (p[0]==2 || p[0]==3));
            unsigned bit=1u<<(p[1]-wireBase);
            assert(!((seen|lift)&bit));
            (p[0]==3?seen:lift)|=bit;
        }
        assert(seen==down && lift==up);
        for(unsigned i=1+6*touch.last[61];i<61;++i)assert(!touch.last[i]);
    };
    for(unsigned n=1;n<=6;n++)send(n,(1u<<n)-1,0);
    auto tmp=f[0];f[0]=f[5];f[5]=tmp;
    f[0].x+=160;send(6,63,0);
    send(5,62,1);send(2,34,28);send(1,32,2);
    send(7,0,32);
}
"""
with tempfile.TemporaryDirectory() as tmp:
    exe=Path(tmp)/'multi'
    subprocess.run([os.environ.get('CXX','clang++'),'-std=c++17','-fsanitize=address,undefined','-fno-sanitize-recover=all',
        '-Ihes/package','-Isheng/package','-Iiceland/package/touch','-DHES_GOODIX=1',
        '-x','c++','-','-o',exe],input=multi,text=True,cwd=root,check=True)
    subprocess.run([exe],check=True)
print('HES HID 1–6 contacts, reordered IDs, individual lifts and seven-contact flood release OK')

# Exercise the complete fixed-width report, including inactive fields that a
# collection parser can still visit. The board's input IDs remain 0..9.
padding = test.split('int main(){')[0] + r"""
int main(){
    touch.attach();touch.expire();
    unsigned collisions=0;
    for(unsigned gesture=0;gesture<1000;gesture++){
        unsigned id=gesture%10;
        for(unsigned k=0;k<13;k++){
            const bool down=k<12;
            clockNs+=10000000;
            auto before=touch.calls;
            HesFinger f={id,3200+64*k,4608+80*k};
            assert(hes_touch_frame(&f,down?1:0) && touch.calls==before+1);
            assert(touch.last[61]==1 && touch.last[1]==(down?3:2) && touch.last[2]==id+wireBase);
            assert(native_touch_ids[0]==int(id));
            for(unsigned j=1;j<10;++j){
                auto pad=touch.last+1+6*j;
                for(unsigned q=0;q<6;q++)assert(!pad[q]);
                if(down && pad[1]==touch.last[2]){++collisions;break;}
            }
        }
        clockNs+=300000000;
    }
    printf("13000 reports, 1000 lifts, active ID shared with padding on %u reports\n",collisions);
    assert(collisions==(wireBase?0u:1200u));

    // Model changed absolute elements, as in IOHIDElementPrivate::processReport,
    // with per-ID state as in IOHIDEventDriver. Also check a count-limited
    // reader. This is a consumer model, not a measurement of the guest driver.
    unsigned char prev[62]{};
    memcpy(prev,touch.last,sizeof(prev));
    unsigned byId=0,byCount=0;
    HesFinger pair[2]={{0,3200,4608},{1,8704,12960}};
    auto step=[&](unsigned fingers){
        const auto before=touch.calls;
        clockNs+=10000000;
        assert(hes_touch_frame(pair,fingers) && touch.calls==before+1);
        for(unsigned j=0;j<10;++j){
            const auto p=touch.last+1+6*j;
            const bool tip=p[0]&1;
            assert(p[1]<=10);
            const unsigned bit=1u<<p[1];
            if(tip || memcmp(p,prev+1+6*j,6))byId=tip?(byId|bit):(byId&~bit);
            if(j<touch.last[61])byCount=tip?(byCount|bit):(byCount&~bit);
        }
        memcpy(prev,touch.last,sizeof(prev));
    };
    step(2);
    assert(byCount==(3u<<wireBase) && byId==byCount);
    step(1); // Explicit lift followed by the surviving finger in slot 1.
    assert(touch.last[61]==2 && touch.last[1]==2 && touch.last[7]==3);
    assert(byCount==(1u<<wireBase) && byId==byCount);
    pair[0].x+=128;
    step(1); // Slot 1 changes to all-zero padding while ID 0 is still down.
    assert(touch.last[61]==1 && byCount==(1u<<wireBase));
    assert(byId==(wireBase?byCount:0u));
    printf("Two to one, changed-slot model: survivor=%s, count-limited reader: held\n",
           byId?"held":"released");
    step(0);
    assert(!byId && !byCount);
}
"""
with tempfile.TemporaryDirectory() as tmp:
    exe=Path(tmp)/'padding'
    subprocess.run([os.environ.get('CXX','clang++'),'-std=c++17','-fsanitize=address,undefined','-fno-sanitize-recover=all',
        '-Ihes/package','-Isheng/package','-Iiceland/package/touch','-DHES_GOODIX=1',
        '-x','c++','-','-o',exe],input=padding,text=True,cwd=root,check=True)
    subprocess.run([exe],check=True)
