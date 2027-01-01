    // Zero-allocated with the IOKit instance. The family retains the validated
    // head while transferred is set. Both the callback and cancellation run
    // under its gate. The optional CPU view owns its own mapping reference.
    IOTimerEventSource *hesFlipTimer;
    struct HesSubmission {
        const OriginalLegacySwapRequest *request;
        uint32_t *pixels;
        uint64_t seq,length,copyStart,presentStart,firstYield;
        unsigned timing,polls;
        bool readback;
        bool gpuCopy=false;
        bool half=false;
    } hesSubmission;

#ifdef HES_GPU_PRESENT
    // A late producer can finish just after an unsuccessful direct claim.
    // Retry the validated head under the gate. Keep Vsync as a fallback.
    uint64_t hesProducerSeq=0;
    unsigned hesProducerAttempts=0;
    bool hesProducerWake=false;
#ifdef HES_WS_FENCE
    uint64_t hesBeforeClaim=0;
    bool hesProducerWatching=false;
    IOInterruptEventSource *hesProducerSignal;
    static void hesProducerFired(OSObject *owner,IOInterruptEventSource *source,int){
        auto *d=static_cast<NativeLegacyDisplay *>(owner);
        if(source!=d->hesProducerSignal || !d->hesProducerWatching ||
           !hes_scanout_unwatch(source,true))return;
        d->hesProducerWatching=false;
        if(!d->hesFlipTimer || !d->hesProducerWake || d->hesSubmission.request)return;
        d->hesFlipTimer->cancelTimeout();
        static unsigned hints;
        if(!(hints++ & 255u))hes_record("MARK DPU FENCE ready");
        hesFlipFired(owner,d->hesFlipTimer);
    }
#endif
    void hesClearProducer(){
#ifdef HES_WS_FENCE
        if(hesProducerWatching){
            (void)hes_scanout_unwatch(hesProducerSignal,false);
            hesProducerWatching=false;
        }
#endif
        hesProducerWake=false;
    }
    void hesRetryProducer(const OriginalLegacySwapRequest *request,bool watchOnly=false){
        if(!primary || !hesFlipTimer || transferred || hesSubmission.request ||
           !request || request!=pendingSwapRequest() || !isValidated(request))return;
        const uint64_t seq=traceId(request);
        if(!seq)return;
        if(seq!=hesProducerSeq){
            hesProducerSeq=seq;
            hesProducerAttempts=0;
        }
        if(hesProducerWake)return;
#ifdef HES_WS_FENCE
        // Acknowledgements may arrive for earlier jobs on the same ring.
        // Bound rechecks even if a new producer is issued immediately.
        if(hesProducerAttempts<4 && hesProducerSignal && hes_scanout_watch(hesProducerSignal,hesBeforeClaim)){
            hesProducerWatching=true;
            // An interrupt normally wins. At 165 Hz a lost first wake used
            // to consume more than a whole period. Fit two guarded retries
            // in the first 4.8 ms, then retain the long backstop and cap.
            const unsigned guard=vsyncHz>=165 && hesProducerAttempts<2 ?
                (hesProducerAttempts?1700u:3100u)*165u/vsyncHz:6200u;
            if(hesFlipTimer->setTimeoutUS(guard)==kIOReturnSuccess){
                ++hesProducerAttempts;
                hesProducerWake=true;
                return;
            }
            hesClearProducer();
        }
#endif
        if(watchOnly || hesProducerAttempts>=2)return;
        const unsigned delay=hesProducerAttempts++ ? 900 : 400;
        hesProducerWake=hesFlipTimer->setTimeoutUS(delay)==kIOReturnSuccess;
    }
#endif

#ifdef HES_GUARDED_SCANOUT
    // One extra, normally disarmed source on the SAME serialized work loop.
    // It is armed by a blocked GPU writer, never by an idle polling loop.
    IOTimerEventSource *hesLeaseTimer;
    bool hesLeaseWake;
#ifdef HES_GPU_PRESENT
    static constexpr unsigned hesLeaseLimit=8;
    uint8_t hesLeasePolls=0;
#endif
    // Keep an already-owned, read-only map alive for the synchronous kick
    // following this private copy. The next request must still call map()
    // on its own descriptor. Only IOKit's copyCompatible may reuse the map.
    // Never keep a pixel pointer or skip any writer check, sync or copy.
    struct HesCopyView {
        IOMemoryMap *pending=nullptr,*previous=nullptr;
        void take(IOMemoryMap *&view,bool eligible,unsigned depth){
            if(!eligible || depth<2 || depth>8 || pending)return;
            pending=view;
            view=nullptr;
        }
        void cancel(){
            auto *p=pending;
            pending=nullptr;
            if(p)p->release();
        }
        struct Completion {
            HesCopyView &owner;
            IOMemoryMap *owned,*outer;
            explicit Completion(HesCopyView &o):owner(o),owned(o.pending),outer(o.previous){
                o.pending=nullptr;
                o.previous=owned; // identity comparison only
            }
            Completion(const Completion &)=delete;
            ~Completion(){
                owner.previous=outer;
                if(owned)owned->release();
            }
        };
    } hesCopyView;
    void hesServiceLease(){
        if(!hesLeaseWake || hesSubmission.request)return;
        hesLeaseWake=false;
#ifdef HES_GPU_PRESENT
        // Leave the gate available for a third protected flip. The timer
        // only retries the original latch check and never releases a page.
        bool defer=false;
        auto *memory=hes_dpu_evict(hesLeaseTimer && hesLeasePolls<hesLeaseLimit &&
                                   hesGpuMode()?&defer:nullptr);
        if(defer){
            if(hesLeaseTimer->setTimeoutUS(1000)==kIOReturnSuccess){
                ++hesLeasePolls;
                hesLeaseWake=true;
                return;
            }
            memory=hes_dpu_evict(nullptr);
        }
        hesLeasePolls=0;
        if(!memory)hesEvictAttempts=0;
#else
        auto *memory=hes_dpu_evict(nullptr);
#endif
        if(!memory)return;
        // Keep the writer asleep until a private replacement is confirmed.
#ifdef HES_GPU_PRESENT
        if(hesGpuMode()){
            if(!hes_dpu_gpu_copy(memory,memory->getLength()==1440ull*2304*8,true)){
                // A pending producer is transient. Let the worker finish with
                // g.lock free. Never retain the borrowed pointer over a yield.
                // Allow up to two panel periods, inside the writer's 250 ms
                // deadline. A late callback rechecks the actual lease.
                if(++hesEvictAttempts<=16 && hesLeaseTimer &&
                   hesLeaseTimer->setTimeoutUS(1000)==kIOReturnSuccess)return;
                hes_record("MARK DPU EVICT_FAIL");
                hes_dpu_boot();
            }
            hesEvictAttempts=0;
            hesFlow.reset();
            return;
        }
#endif
        auto *view=memory->map(kIOMapAnywhere|kIOMapReadOnly|kIOMapCopybackCache);
        bool ok=false;
        constexpr uint64_t bytes=1440ull*2304*4;
        if(view && view->getVirtualAddress() && view->getLength()==bytes*2){
            auto *target=hes_dpu_target();
            if(target && hes_sync_fp16(view->getVirtualAddress(),view->getLength()) &&
               convertHalfRows(target,bytes,5760,reinterpret_cast<const void *>(view->getVirtualAddress()),
                               bytes*2,11520,1440,2304,0,true))ok=hes_dpu_commit(target);
        }else if(view && view->getVirtualAddress() && view->getLength()==bytes &&
                 memory->getLength()==bytes){
            // Only a conflicting writer needs a private snapshot of the front.
            // Keep the lease until the replacement is confirmed on both pipes.
            auto *target=hes_dpu_target();
            if(target){
                flush_dcache64(view->getVirtualAddress(),unsigned(bytes),false);
                if(native_legacy_copy_pixels(target,bytes,5760,
                       reinterpret_cast<const void *>(view->getVirtualAddress()),bytes,5760,1440,2304))
                    ok=hes_dpu_commit(target);
            }
        }
        OSSafeReleaseNULL(view);
        if(!ok){
            hes_record("MARK DPU EVICT_FAIL");
            hes_dpu_boot();
        }
        hesFlow.reset();
    }
    static void hesLeaseFired(OSObject *owner,IOTimerEventSource *source){
        auto *d=static_cast<NativeLegacyDisplay *>(owner);
        if(source!=d->hesLeaseTimer)return;
        d->hesLeaseWake=true;
        d->hesServiceLease();
    }
#endif

    void hesCancelFlip(){
#ifdef HES_BLANK_PACE
        hesBlank={};
#endif
#ifdef HES_GPU_PRESENT
        hesProducerSeq=0;
        hesProducerAttempts=0;
        hesClearProducer();
#endif
#ifdef HES_FRAME_FLOW
        if(primary)hesFlow.reset();
#endif
        if(hesFlipTimer)hesFlipTimer->cancelTimeout();
#ifdef HES_GUARDED_SCANOUT
        hesCopyView.cancel();
#endif
        if(hesSubmission.request){
            hesSubmission={};
            (void)hes_dpu_poll(true);
        }
#ifdef HES_GUARDED_SCANOUT
        if(primary){
#ifdef HES_GPU_PRESENT
            // Shutdown must settle a deferred edge under the gate.
            hesLeasePolls=hesLeaseLimit;
#endif
            hesServiceLease();
#ifdef HES_GPU_PRESENT
            hesLeasePolls=0;
#endif
        }
#endif
    }
    void hesPollFlip(){
        if(!hesSubmission.request)return;
#ifdef HES_GPU_PRESENT
        hesClearProducer();
#endif
        ++hesSubmission.polls;
        int state=hes_dpu_poll(false);
        if(!state){
#ifdef HES_GUARDED_SCANOUT
            if(hesFlipTimer && hesFlipTimer->setTimeoutUS(hes_dpu_poll_us())==kIOReturnSuccess){
#else
            if(hesFlipTimer && hesFlipTimer->setTimeoutMS(1)==kIOReturnSuccess){
#endif
                if(hesSubmission.timing && hesSubmission.polls==1)
                    hesSubmission.firstYield=mach_absolute_time();
                return;
            }
            state=hes_dpu_poll(true);
        }
        const auto job=hesSubmission;
        hesSubmission={};
#ifdef HES_GUARDED_SCANOUT
        HesCopyView::Completion releaseView(hesCopyView);
        if(!job.pixels && state>0){
#ifdef HES_GPU_PRESENT
            if(job.gpuCopy)hes_dpu_gpu_latched();
            else
#endif
            hes_dpu_borrowed_latched();
        }
        hesServiceLease();
#endif
        const auto *request=job.request;
        // A stale callback must never retire a different generation, including
        // a request allocated at the same address after a queue reset.
        if(!isValidated(request) || request!=pendingSwapRequest() || traceId(request)!=job.seq){
#ifdef HES_FRAME_FLOW
            hesFlow.reset();
#endif
            transferred=false;
            kickSwapQueue();
            return;
        }
        if(state<0){
#ifdef HES_FRAME_FLOW
            hesFlow.reset();
#endif
            // Same bounded GOP fallback as synchronous commit, after rollback.
            hes_dpu_boot();
#ifdef HES_GUARDED_SCANOUT
            if(!job.pixels){
                // Recheck the validated head after rollback, outside this kick.
                transferred=false;
#ifdef HES_GPU_PRESENT
                if(hesGpuMode()){
                    timedKickDeferred=true;
                    armVsync();
                    return;
                }
#endif
                kickSwapQueue();
                return;
            }
#endif
            if(!bootMapping || job.length!=1440ull*2304*4 || bootMapping->getLength()<job.length){
                native_legacy_transfer_observed(kIOReturnNotReady,request,0);
                transferred=false;
                return;
            }
            auto out=reinterpret_cast<volatile uint32_t *>(bootMapping->getVirtualAddress());
            for(unsigned k=0;k<1440u*2304;k++)out[k]=job.pixels[k];
        }
        __asm__ volatile("dsb sy" ::: "memory");
        const uint64_t confirmed=mach_absolute_time();
#ifdef HES_FRAME_FLOW
#if defined(HES_ASYNC_CLIENT) && defined(HES_GPU_PRESENT) && defined(HES_GUARDED_SCANOUT)
        if(state>0 && !job.pixels)hesFlow.source(job.gpuCopy,job.half);
#if defined(HES_WS_FENCE) && defined(HES_FRAME_VOTE)
        if(state>0 && !job.pixels && job.seq==hesProducerSeq && hesProducerAttempts)
            hesFlow.pending.waitedForProducer=true;
#endif
#endif
        if(state>0)hesFlow.confirm(job.seq,confirmed,validatedCount());
#endif
        if(job.timing || state<0){
            uint64_t ns=0,yieldNs=0;
            if(job.timing)absolutetime_to_nanoseconds(confirmed-job.presentStart,&ns);
            if(job.firstYield)absolutetime_to_nanoseconds(job.firstYield-job.presentStart,&yieldNs);
            char line[96];
            snprintf(line,sizeof(line),"MARK DPU PRESENT %u ok=%u us=%llu polls=%u yield_us=%llu",
                job.timing,state>0?1u:0u,(unsigned long long)(ns/1000),job.polls,
                (unsigned long long)(yieldNs/1000));
            hes_record(line);
        }
        uint64_t copyEnd;
        __asm__ volatile("isb\n\tmrs %0, cntpct_el0":"=r"(copyEnd));
        if(job.pixels)native_legacy_copy_timing_observed(copyEnd-job.copyStart,job.length);
        if(job.readback && bootMapping)
            hesDisplayReadback(3,job.timing,bootMapping->getPhysicalAddress(),5760);
        hes_note_frame(12);
        native_legacy_transfer_observed(kIOReturnSuccess,request,job.length);
#ifdef HES_GUARDED_SCANOUT
        if(!job.pixels){finishTransfer(request,true,confirmed);return;}
#endif
        finishTransfer(request,false,confirmed);
    }
    static void hesFlipFired(OSObject *owner,IOTimerEventSource *source){
        auto *d=static_cast<NativeLegacyDisplay *>(owner);
        if(source!=d->hesFlipTimer)return;
#ifdef HES_GPU_PRESENT
        if(d->hesProducerWake && !d->hesSubmission.request){
            d->hesClearProducer();
            const auto *request=d->pendingSwapRequest();
            if(d->timedKickDeferred && !d->transferred && request &&
               d->isValidated(request) && d->traceId(request)==d->hesProducerSeq){
                d->timedKickDeferred=false;
                d->kickSwapQueue();
            }
            return;
        }
#endif
        d->hesPollFlip();
    }
    void hesStartFlipTimer(IOWorkLoop *loop){
        if(!loop || hesFlipTimer)return;
        auto *timer=IOTimerEventSource::timerEventSource(this,&NativeLegacyDisplay::hesFlipFired);
        if(!timer)return;
        if(loop->addEventSource(timer)!=kIOReturnSuccess){timer->release();return;}
        hesFlipTimer=timer;
#ifdef HES_WS_FENCE
        if(primary){
            auto *signal=IOInterruptEventSource::interruptEventSource(this,&NativeLegacyDisplay::hesProducerFired);
            if(signal && loop->addEventSource(signal)!=kIOReturnSuccess){signal->release();signal=nullptr;}
            hesProducerSignal=signal;
            if(signal)signal->enable();
        }
#endif
#ifdef HES_GUARDED_SCANOUT
        auto *lease=IOTimerEventSource::timerEventSource(this,&NativeLegacyDisplay::hesLeaseFired);
        if(lease && loop->addEventSource(lease)!=kIOReturnSuccess){lease->release();lease=nullptr;}
        hesLeaseTimer=lease;
#endif
    }
    void hesStopFlipTimer(){
        if(!hesFlipTimer)return;
        IOTimerEventSource *timer=nullptr;
        auto cancel=[](OSObject *owner,void *target,void *,void *,void *)->IOReturn {
            auto *d=static_cast<NativeLegacyDisplay *>(owner);
            *static_cast<IOTimerEventSource **>(target)=d->hesFlipTimer;
            d->hesCancelFlip();
#ifdef HES_WS_FENCE
            if(d->hesProducerSignal)d->hesProducerSignal->disable();
#endif
#ifdef HES_GUARDED_SCANOUT
            if(d->hesLeaseTimer){
                hes_dpu_boot();
                hes_scanout_detach(d->hesLeaseTimer);
                d->hesLeaseTimer->cancelTimeout();
            }
#endif
            d->hesFlipTimer=nullptr;
            return kIOReturnSuccess;
        };
        if(auto *loop=getWorkLoop()){
            loop->runAction(cancel,this,&timer);
            if(timer)loop->removeEventSource(timer);
#ifdef HES_WS_FENCE
            if(hesProducerSignal)loop->removeEventSource(hesProducerSignal);
#endif
#ifdef HES_GUARDED_SCANOUT
            if(hesLeaseTimer)loop->removeEventSource(hesLeaseTimer);
#endif
        }else cancel(this,&timer,nullptr,nullptr,nullptr);
#ifdef HES_WS_FENCE
        OSSafeReleaseNULL(hesProducerSignal);
#endif
#ifdef HES_GUARDED_SCANOUT
        OSSafeReleaseNULL(hesLeaseTimer);
#endif
        OSSafeReleaseNULL(timer);
    }
