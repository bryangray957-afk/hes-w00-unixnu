// Exercise the generated display's timer methods against the real HesDpu.cpp.
using IOReturn=int;
constexpr int kIOReturnNotReady=1;
struct OriginalLegacySwapRequest {};
static unsigned observed,failures,timings,samplesDone;
static void native_legacy_transfer_observed(int err,const OriginalLegacySwapRequest*,uint64_t length){
    if(err){++failures;assert(!length);}
    else{assert(length==Bytes);++observed;}
}
static void native_legacy_copy_timing_observed(uint64_t,uint64_t n){assert(n==Bytes);++timings;}
static void hes_note_frame(unsigned n){assert(n==12);++samplesDone;}
static void hesDisplayReadback(unsigned p,unsigned n,uint64_t base,unsigned stride){
    assert(p==3 && n && base==Panel && stride==Stride);
}
struct IOTimerEventSource:OSObject{
    unsigned arms=0;
    bool refuse=false,armed=false;
    void cancelTimeout(){armed=false;}
    int setTimeoutMS(unsigned t){assert(t==1);++arms;armed=!refuse;return refuse?-1:0;}
    int setTimeoutUS(unsigned t){assert(t>=400 && t<=2300);return setTimeoutMS(1);}
    static IOTimerEventSource *timerEventSource(OSObject*,void(*)(OSObject*,IOTimerEventSource*)){
        return new IOTimerEventSource;
    }
};
struct IOWorkLoop{
    int active=0;
    bool fail=false;
    int addEventSource(IOTimerEventSource*){if(fail)return -1;++active;return 0;}
    void removeEventSource(IOTimerEventSource *t){assert(!t->armed && active>0);--active;}
    int runAction(int(*fn)(OSObject*,void*,void*,void*,void*),OSObject *owner,void *out){
        return fn(owner,out,nullptr,nullptr,nullptr);
    }
};
struct Boot{
    uint32_t *out=nullptr;
    unsigned length=Bytes;
    uint64_t getLength(){return length;}
    uint64_t getPhysicalAddress(){return Panel;}
    uintptr_t getVirtualAddress(){return uintptr_t(out);}
};
#define OSSafeReleaseNULL(obj) do {if(obj)(obj)->release();(obj)=nullptr;} while(0)
struct NativeLegacyDisplay:OSObject{
#ifdef HES_GPU_PRESENT
    unsigned hesEvictAttempts=0;
    static bool hesGpuMode(){return useGpu;}
    bool timedKickDeferred=false;
    void armVsync(){assert(timedKickDeferred);}
#endif
#ifdef HES_GUARDED_SCANOUT
    bool primary=true;
    IOMemoryMap *inside=nullptr;
#endif
    IOWorkLoop loop{};
    IOWorkLoop *getWorkLoop(){return &loop;}
    OriginalLegacySwapRequest a{},b{};
    const OriginalLegacySwapRequest *head=&a;
    const OriginalLegacySwapRequest *pendingSwapRequest(){return head;}
    bool valid=true,transferred=false;
    uint64_t seq=7;
    unsigned completes=0,kicks=0;
    Boot *bootMapping=nullptr;
    bool isValidated(const OriginalLegacySwapRequest *r){return valid && r==&a;}
    uint64_t traceId(const OriginalLegacySwapRequest*){return seq;}
    void kickSwapQueue(){assert(!transferred);++kicks;}
    void finishTransfer(const OriginalLegacySwapRequest *r,bool force,uint64_t when){
        assert(r==&a && when && transferred && !hesSubmission.request);
#ifdef HES_GUARDED_SCANOUT
        assert(force==(inside==nullptr)); // direct lease vs converted private slot
        if(inside){
            assert(inside==hesCopyView.previous && inside->refs==1 && !hesCopyView.pending);
            // Simulate the next synchronous kick acquiring its own reference.
            auto *next=inside->map();
            hesCopyView.take(next,true,2);
            assert(!next && inside->refs==2);
        }
#else
        assert(!force);
#endif
        assert(!queued.next && observed==completes+1);
        ++completes;transferred=false;
    }
#include "HesFlipTimer.inc"
    void tick(){
        auto *t=hesFlipTimer;
        assert(t && t->armed);
        t->armed=false;
        hesFlipFired(this,t);
    }
    void submit(uint32_t *out){
        assert(!hesSubmission.request && !transferred && hes_dpu_submit(out));
        transferred=true;
        hesSubmission={head,out,seq,Bytes,0,mach_absolute_time(),0,flips+1,0,true};
        hesPollFlip();
    }
};

#ifdef HES_EDGE_PRESENT
static void testOverlap(NativeLegacyDisplay &d,unsigned *pixels,const std::string &arg){
    constexpr auto second=M+Dsi[0]+0xa4,config=M+Dsi[0]+0x2b4;
    assert(counter==Dsi[0]+0xac && te==Dsi[0]+0x214);
    const auto old=front;
    overlap.verified=arg!="pipe-unverified";
    regs[config]=refresh::single;
    regs[second]=615;
    if(arg=="pipe-tewrap")regs[T]=~0u-70000;
    if(arg=="pipe-invalid")regs[second]=~0u;
    if(arg=="pipe-slow")regs[config]=refresh::inherited;
    d.submit(pixels);
    assert(overlap.tries==1 && !overlap.held && !d.completes && !hes_dpu_target());
    if(arg=="pipe-cancel"){
        d.hesCancelFlip();
        assert(!d.completes && !queued.next && !overlap.held && !overlap.accepted);
        return;
    }
    // A matching TE alone, a frame counter alone or an unsignalled flush
    // never qualifies for overlap. The old post-flush wait must still work.
    if(arg!="pipe-noac")++regs[F];
    if(arg!="pipe-noa4")++regs[second];
    if(arg!="pipe-note")regs[T]+=arg=="pipe-longte"?320000:160000;
    if(arg!="pipe-flush")regs[M+Flush]=0;
    if(arg=="pipe-skipped"){++regs[F];++regs[second];}
    if(arg=="pipe-delayed")nowNs+=17000000;
    if(arg=="pipe-changed")regs[config]=refresh::inherited;
    if(arg=="pipe-owner")regs[M+Vig[1]+0x4c]=Panel;
    if(arg=="pipe-fault")regs[C+0x58]=2;
    if(arg=="pipe-generation")++d.seq;
    d.tick();
    if(arg=="pipe-owner" || arg=="pipe-fault"){
        assert(!gDpu.live && !overlap.accepted && !hes_dpu_target() && flips==2);
        return;
    }
    if(arg=="pipe-ok" || arg=="pipe-fast" || arg=="pipe-tewrap" ||
       arg=="pipe-stall" || arg=="pipe-idle" || arg=="pipe-generation" || arg=="pipe-boot"){
        assert(overlap.held==old && overlap.accepted==1 && !queued.next && front==addr(0));
        assert(!hes_dpu_submit(pixels) && !hes_dpu_commit(pixels));
        assert(flips==3 && d.completes==unsigned(arg!="pipe-generation"));
        if(arg=="pipe-generation")assert(d.kicks==1 && !observed);
        if(arg=="pipe-stall"){
            freeze=60;
            assert(!hes_dpu_target() && !gDpu.live && !overlap.verified && overlap.failed==1);
            assert(!hes_dpu_target() && !hes_dpu_submit(pixels));
            return;
        }
        if(arg=="pipe-boot"){
            hes_dpu_boot();
            assert(!overlap.held && front==Panel && gDpu.live);
            return;
        }
        if(arg=="pipe-ok")++regs[F];
        if(arg=="pipe-idle")regs[F]+=200;
        const unsigned before=samples;
        assert(hes_dpu_target()==slots[1].cpu && !overlap.held);
        assert((samples==before)==(arg=="pipe-ok"));
        if(arg=="pipe-ok"){
            // Mixed producer delays. Neither slot can be borrowed while
            // queued, or overwritten before an extra interface edge.
            for(unsigned i=0;i<128;++i){
                const unsigned prior=front;
                auto *back=hes_dpu_target();
                assert(back && back!=slots[prior==addr(1)].cpu);
                d.submit(back);
                assert(!hes_dpu_target());
                regs[M+Flush]=0;regs[T]+=160000;++regs[F];++regs[second];
                nowNs+=8300000;
                d.tick();
                assert(overlap.held==prior && front!=prior && !d.transferred);
                if(i%2)++regs[F];
                assert(hes_dpu_target()==slots[prior==addr(1)].cpu && !overlap.held);
            }
            assert(overlap.tries==129 && overlap.accepted==129 && overlap.waits==64);
            assert(!overlap.failed && d.completes==129 && observed==129 && flips==131);
        }
        return;
    }
    assert(!overlap.accepted && !overlap.held && !d.completes && queued.next);
    if(arg=="pipe-flush"){
        regs[M+Flush]=0;
        ++regs[F];++regs[second];regs[T]+=160000;
        d.tick();assert(!d.completes);
    }
    ++regs[F];d.tick();
    assert(!overlap.accepted && !queued.next && d.completes==1 && front==addr(0));
}
#endif

static void testQueued(const std::string &arg){
    NativeLegacyDisplay d{};
    auto *p=hes_dpu_target();
    assert(p && !hes_dpu_submit(p) && hes_dpu_commit(p));
    p=hes_dpu_target();
    assert(p && !hes_dpu_submit(p) && hes_dpu_commit(p));
    assert(front==addr(1) && flips==2 && !wide && formatWrites==0);
    d.loop.fail=true;
    d.hesStartFlipTimer(&d.loop);
    assert(!d.hesFlipTimer && !d.loop.active);
    d.loop.fail=false;
    d.hesStartFlipTimer(&d.loop);
    d.hesStartFlipTimer(&d.loop);
    auto *t=d.hesFlipTimer;
    assert(t && d.loop.active==1);
    p=hes_dpu_target();
    assert(!hes_dpu_submit(nullptr) && !hes_dpu_submit(slots[1].cpu));
    monitor=true;assert(!hes_dpu_submit(p));monitor=false;
    Boot boot{};
    boot.out=new uint32_t[Bytes/4]{};
    d.bootMapping=&boot;
    p[0]=1;p[Bytes/4-1]=1234;
#ifdef HES_EDGE_PRESENT
    if(arg.rfind("pipe-",0)==0){
        testOverlap(d,p,arg);
        d.hesStopFlipTimer();
        assert(!d.loop.active && !d.hesFlipTimer && !t->refs && !queued.next);
        delete[] boot.out;delete t;
        return;
    }
#endif
    if(arg=="timerfail")t->refuse=true;
    unsigned before=samples;
    d.submit(p);
    if(arg=="timerfail"){
        assert(samples>before && d.completes==1 && front==addr(0));
    }else{
        // Submission yields the gate immediately. Neither slot is recyclable.
        assert(samples==before && flips==2 && front==addr(1) && t->armed && !d.completes);
        assert(!hes_dpu_target() && !hes_dpu_submit(p) && !hes_dpu_commit(p));
        assert(!hes_dpu_commit(slots[1].cpu) && flushes==3);
        if(arg=="cancel" || arg=="stop"){
            if(arg=="cancel")d.hesCancelFlip();
            else d.hesStopFlipTimer();
            assert(!t->armed && !queued.next && !d.hesSubmission.request && !d.completes && !observed);
            NativeLegacyDisplay::hesFlipFired(&d,t);
            assert(!d.completes && !observed && hes_dpu_target()==slots[1].cpu);
        }else if(arg=="stuck" || arg=="deadline" || arg=="fsr" || arg=="shortboot"){
            if(arg=="fsr")regs[C+0x58]=2;
            else if(arg=="deadline")nowNs+=50000001;
            else if(arg=="shortboot"){boot.length=Bytes-1;regs[C+0x58]=2;}
            else stall=true;
            for(int i=0;i<55 && t->armed;i++)d.tick();
            assert(!gDpu.live && !t->armed && !queued.next && !hes_dpu_target());
            if(arg=="shortboot")assert(!d.completes && failures==1 && !boot.out[0]);
            else assert(d.completes==1 && boot.out[0]==1 && boot.out[Bytes/4-1]==1234);
            assert(slots[0].prepared && slots[1].prepared);
        }else{
            // An edge before flush clear is insufficient. A subsequent edge is mandatory.
            regs[F]+=3;d.tick();
            assert(!d.completes && t->armed);
            regs[M+Flush]=0;
            if(arg=="wrap")regs[F]=~1u;
            d.tick();d.tick();
            assert(front==addr(1) && !d.completes && !hes_dpu_target());
            if(arg=="reflush"){
                regs[M+Flush]=gDpu.flushMask;d.tick();
                regs[M+Flush]=0;++regs[F];d.tick();
                assert(t->armed && !d.completes);
            }
            if(arg=="lostpipe")regs[M+Vig[0]+0x4c]=Panel;
            if(arg=="replace")d.head=&d.b;
            if(arg=="generation")++d.seq;
            if(arg=="invalidate")d.valid=false;
            if(arg=="wrap"){++regs[F];d.tick();assert(!d.completes);}
            ++regs[F];d.tick();
            assert(!queued.next && !t->armed);
            if(arg=="replace" || arg=="generation" || arg=="invalidate"){
                assert(!d.completes && !observed && d.kicks==1);
            }else if(arg=="lostpipe"){
                assert(!gDpu.live && boot.out[0]==1 && d.completes==1 && flips==2);
            }else{
                assert(d.completes==1 && !boot.out[0] && front==addr(0) && flips==3);
                NativeLegacyDisplay::hesFlipFired(&d,t);
                assert(d.completes==1 && !d.transferred && hes_dpu_poll(false)<0);
                for(int i=0;i<64;i++){
                    unsigned *target=hes_dpu_target();
                    assert(target && target!=slots[front==addr(1)].cpu);
                    d.submit(target);
                    IOSleep(1);d.tick();
                    assert(t->armed && !hes_dpu_target());
                    IOSleep(1);d.tick();
                    assert(!t->armed && flips==unsigned(i+4) && d.completes==unsigned(i+2));
                }
                assert(!formatWrites && flushes==flips && observed==timings && timings==samplesDone);
            }
        }
    }
    d.hesStopFlipTimer();
    d.hesStopFlipTimer();
    assert(!d.loop.active && !d.hesFlipTimer && !t->refs && !queued.next);
    delete[] boot.out;
    delete t;
}
