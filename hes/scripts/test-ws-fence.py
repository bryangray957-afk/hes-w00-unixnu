"""Exercise the actual compositor classification and GMU notification code without a device."""
from pathlib import Path
import subprocess, tempfile
from hes_baldur import ROOT, OBJC
from hes_metal_present import composer

gpu=ROOT/'hes/gpu'
with tempfile.TemporaryDirectory() as temp:
    p=Path(temp)
    (p/'.hes-baldur-rev').touch()
    mm=(ROOT/'NativeMetal'/OBJC).read_text()
    begin=mm.index('static inline BOOL nm_v2_is_ws_linear_iosurface_write(')
    end=mm.index('\n}',begin)+2
    code=p/OBJC
    code.parent.mkdir(parents=True)
    code.write_text('// HES_DISABLE_ORDERED_PRESENT hesWindowSubmit.close();\n'+mm[begin:end]+
        '\n    if (__builtin_expect(hasDirectCaptureWrite && !hasAnyPresent &&')
    composer(p)
    body=code.read_text().split('    if (st && st->_acceleratorPort')[0]
    timer=(ROOT/'hes/display/HesFlipTimer.inc').read_text()
    retry=timer[timer.index('    void hesClearProducer()'):timer.index('\n#endif\n\n#ifdef HES_GUARDED_SCANOUT')]
    test=p/'fence.cpp'
    test.write_text(r'''
#include <atomic>
#include <cstdlib>
#include <cassert>
#include "HesWindowSubmit.h"
using BOOL=bool;
using OSType=unsigned;
constexpr bool NO=false, YES=true;
static bool ws=true, replay=false, mainThread=true;
static std::atomic<bool> gNmWsFinishHooked{true},gNmWsInExternalUpdate{true};
static std::atomic<uint64_t> gNmWsExternalUpdateStartNs{10};
static HesWindowSubmit hesWindowSubmit;
static uint64_t now=10;
#define clock_gettime_nsec_np(...) now
int pthread_main_np(){return mainThread;}
bool nm_v2_is_window_server_proc(){return ws;}
bool nm_v2_is_replayd_proc(){return replay;}
struct Surface { unsigned fmt=0; bool used=false; };
unsigned IOSurfaceGetPixelFormat(Surface *s){return s->fmt;}
bool IOSurfaceIsInUse(Surface *s){return s->used;}
enum {NM_LAYOUT_UBWC_4=4};
struct NMV2Texture {
    NMV2Texture *_parentTexture=nullptr;
    Surface *_iosurface=nullptr;
    bool _iosurfaceShadowRoot=false,_iosurfaceRoot=true;
    unsigned _layout=0;
};
'''+body+r'''
static bool pending=true, locked=false;
static unsigned retired=41;
extern "C" unsigned hesGmuRetiredFence(){return retired;}
bool hesGmuPending(){assert(locked);return pending;}
void IOLockLock(int *){assert(!locked);locked=true;}
void IOLockUnlock(int *){assert(locked);locked=false;}
struct IOInterruptEventSource{
    int count=0;
    void interruptOccurred(void *,void *,int){assert(locked);++count;}
};
struct Submit{
    bool failed=false;
    bool preemptDead(){return false;}
    bool poisoned(){return failed;}
} submit;
static int lock;
struct {bool published=true; int *lockPtr=&::lock; int *lock=lockPtr;
        Submit *submit=&::submit;bool retire_in_flight=false;} g;
#include "producer_wake.inc"
#define HES_WS_FENCE 1
struct OriginalLegacySwapRequest { uint64_t id; } head{1},other{2};
struct Display {
    bool primary=true,transferred=false,hesProducerWake=false,hesProducerWatching=false;
    uint64_t hesProducerSeq=0;
    uint64_t hesBeforeClaim=0;
    unsigned hesProducerAttempts=0,vsyncHz=120;
    IOInterruptEventSource *hesProducerSignal;
    OriginalLegacySwapRequest *pendingSwapRequest(){return &head;}
    bool isValidated(const OriginalLegacySwapRequest *p){return p==&head;}
    uint64_t traceId(const OriginalLegacySwapRequest *p){return p->id;}
    struct {void *request=nullptr;} hesSubmission;
    enum { kIOReturnSuccess=0 };
    struct Timer {
        bool fail=false;
        unsigned us=0;
        int setTimeoutUS(unsigned v){us=v;return fail;}
    } t,*hesFlipTimer=&t;
''' + retry + r'''
};
void ack(bool ok){IOLockLock(g.lock);hesNotifyProducer(ok);IOLockUnlock(g.lock);}
int main(int argc, char **){
    unsetenv("NATIVE_METAL_DISABLE_CAPTURE_SYNC");
    unsetenv("HES_DISABLE_WS_FENCE_OVERLAP");
    if(argc>1)setenv("HES_DISABLE_WS_FENCE_OVERLAP","1",1);
    Surface s;
    NMV2Texture base,view;
    base._iosurface=&s;
    view._parentTexture=&base;
    auto capture=[&](){return nm_v2_is_ws_linear_iosurface_write(&view);};
    assert(capture());
    hesWindowSubmit.begin(now,true);
    if(argc>1){assert(capture());s.used=true;assert(capture());return 0;}
    assert(!capture());
    ws=false;replay=true;s.used=true;assert(capture());
    replay=false;assert(!capture());ws=true;s.used=false;
    mainThread=false;assert(capture());mainThread=true;
    gNmWsFinishHooked=false;assert(capture());gNmWsFinishHooked=true;
    gNmWsInExternalUpdate=false;assert(capture());gNmWsInExternalUpdate=true;
    now=9;assert(capture());now=150000010;assert(capture());
    now=11;hesWindowSubmit.begin(now,true);assert(capture());
    hesWindowSubmit.close();assert(capture());hesWindowSubmit.close();
    hesWindowSubmit.begin(now,false);assert(capture());hesWindowSubmit.close();
    s.used=true;assert(!capture());s.used=false;assert(capture());
    assert(gHesCompositionSeen.load()==3);
    base._iosurfaceShadowRoot=true;assert(!capture());base._iosurfaceShadowRoot=false;
    base._layout=4;assert(!capture());base._layout=0;
    s.fmt=0x26424741;assert(!capture());

    IOInterruptEventSource one,two;
    auto watch=[](auto *source){return hes_scanout_watch(source,hes_scanout_progress());};
    pending=false;assert(!watch(&one));pending=true;
    g.retire_in_flight=true;assert(watch(&one) && !hes_scanout_unwatch(&one,true));
    assert(hes_scanout_unwatch(&one,false));g.retire_in_flight=false;
    submit.failed=true;assert(!watch(&one));submit.failed=false;
    assert(watch(&one));assert(!watch(&two));
    assert(!hes_scanout_unwatch(&two,false));assert(!hes_scanout_unwatch(&one,true));
    ack(true);ack(true);assert(one.count==1);assert(hes_scanout_unwatch(&one,true));
    assert(watch(&one));ack(true);assert(hes_scanout_unwatch(&one,false));
    assert(watch(&one));assert(!hes_scanout_unwatch(&one,true));
    ack(false);assert(!hes_scanout_unwatch(&one,true));
    assert(watch(&one));assert(hes_scanout_unwatch(&one,false));
    ack(true);assert(!locked && one.count==2 && !two.count && !hesProducerSource);
    // Missed acknowledgement before watch, with and without a later job.
    for(unsigned next=0;next<2;++next){
        pending=next;
        const unsigned old=retired++;
        const auto count=one.count;
        submit.failed=true;assert(!hes_scanout_watch(&one,old));submit.failed=false;
        g.retire_in_flight=true;assert(hes_scanout_watch(&one,old) && one.count==count);
        ack(true);assert(!hes_scanout_unwatch(&one,true) && one.count==count);
        assert(hes_scanout_unwatch(&one,false));g.retire_in_flight=false;
        assert(hes_scanout_watch(&one,old) && one.count==count+1);
        assert(!hes_scanout_watch(&two,old));ack(true);assert(one.count==count+1);
        assert(hes_scanout_unwatch(&one,true) && !hes_scanout_unwatch(&one,true));
    }
    retired=0;
    assert(hes_scanout_watch(&one,~0u) && hes_scanout_unwatch(&one,false));
    assert(watch(&one) && !hes_scanout_unwatch(&one,true));
    assert(hes_scanout_unwatch(&one,false) && !locked);
    Display d;d.hesProducerSignal=&two;
    d.hesRetryProducer(&other,true);
    assert(!d.hesProducerWake && !hesProducerSource);
    pending=false;d.hesRetryProducer(&head,true);
    assert(!d.hesProducerWake && !d.t.us && !d.hesProducerAttempts);
    ++retired; // Finished in the gap between the direct claim and watch.
    auto count=two.count;
    d.hesRetryProducer(&head,true);
    assert(d.hesProducerWake && d.hesProducerWatching && d.t.us==6200 && two.count==count+1);
    d.hesRetryProducer(&head,true);
    assert(d.hesProducerAttempts==1 && two.count==count+1);
    d.hesClearProducer();
    ++head.id;d.hesBeforeClaim=retired;pending=true;d.t.fail=true;
    d.hesRetryProducer(&head,true);
    assert(!d.hesProducerWake && !d.hesProducerAttempts && !hesProducerSource && !locked);
    d.t.fail=false;
    d.vsyncHz=165;
    for(unsigned k=0;k<4;++k){
        d.hesRetryProducer(&head,true);
        assert(d.hesProducerWake && d.hesProducerWatching);
        assert(d.t.us==(k==0?3100u:k==1?1700u:6200u));
        ack(true);d.hesClearProducer();
    }
    d.hesRetryProducer(&head,true);
    assert(!d.hesProducerWake && !hesProducerSource && !locked);
    // No pending GMU command. The acquire pass is the sole blocker.
    pending=false;
    auto progress=hes_scanout_progress();
    g.retire_in_flight=true;
    assert(watch(&two));count=two.count;
    ack(true);assert(two.count==count);
    IOLockLock(g.lock);g.retire_in_flight=false;hesRetireReleased();IOLockUnlock(g.lock);
    assert(two.count==count+1 && hes_scanout_unwatch(&two,true));
    // The same transition can win the race between claim and watch.
    assert(hes_scanout_watch(&two,progress) && two.count==count+2);
    assert(hes_scanout_unwatch(&two,true) && !watch(&two));
    g.retire_in_flight=true;assert(watch(&one));
    IOLockLock(g.lock);g.retire_in_flight=false;submit.failed=true;hesRetireReleased();IOLockUnlock(g.lock);
    assert(!hesProducerSource && !hes_scanout_unwatch(&one,true));
}
''')
    binary=p/'test'
    subprocess.run(['clang++','-std=c++17','-I',gpu,test,'-o',binary],check=True)
    for args in ([],['disable']):subprocess.run([binary,*args],check=True)
print('WindowServer capture, replayd, opt-out, nested updates and GMU wake/cancel OK')
