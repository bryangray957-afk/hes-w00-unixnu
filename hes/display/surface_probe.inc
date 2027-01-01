        // Check EVERY mapped CPU source, including the frames between audits.
        // The lock-free queue sample can predate the producer's submit lock.
        HesPendingFrame attempt=hesPending;
        hesPending={};
        const bool hesRetry=attempt.head==request;
        __atomic_add_fetch(hes_present_counts,1u,__ATOMIC_RELAXED);
        if(!hesRetry)__atomic_store_n(hes_present_counts+5,0u,__ATOMIC_RELAXED);
        if(!hesRetry){
            attempt={};
            attempt.head=request;
            attempt.global=hes_wait_scanout(attempt.initial);
        }
        const unsigned copyId=hesCopies+1;
        // Arm before the next sampled window. The compositor can have the
        // next source already queued, so include one frame of lead time.
        const unsigned hesWindow=copyId<=1024 && (hessample::sampleTrio(copyId+1) ||
            hessample::sampleTrio(copyId+2))?copyId:0;
        using HesRead=HesSurfaceRead<NativeAdrenoSurfaceFenceInfo>;
        const uint64_t hesLength=memory->getLength();
        uint64_t hesFirst=0,hesMid=0,hesLast=0;
        bool hesWired=false;
        if(hesLength>=4096 && !(hesLength&4095) && memory->prepare()==kIOReturnSuccess){
            hesWired=true;
            auto page=[&](uint64_t offset)->uint64_t{
                IOByteCount span=0;
                const uint64_t pa=memory->getPhysicalSegment(offset,&span,kIOMemoryMapperNone);
                return span>=4096 && !(pa&4095)?pa:0;
            };
            hesFirst=page(0);
            hesMid=page((hesLength/2)&~4095ULL);
            hesLast=page(hesLength-4096);
            memory->complete();
            if(!hesFirst || !hesMid || !hesLast)hesFirst=hesMid=hesLast=0;
        }
        auto hesQuery=[&](){
            HesRead snapshot{};
            snapshot.known=hes_surface_state(hesFirst,hesMid,hesLast,hesLength,&snapshot.info,
                &snapshot.generation,&snapshot.software,&snapshot.stamp,hesWindow);
            return snapshot;
        };
        // Page preparation, GPU lock, sleeps and the copy never overlap.
        auto hesDefer=[&](const HesRead &s,uint64_t targets,unsigned why){
            if(s.blocked())why|=s.info.detail_state==1?HesPendingFrame::Busy:HesPendingFrame::Unknown;
            if(s.known){
                attempt.required=targets;
                attempt.epoch=s.info.recovery_epoch;
            }
            const bool changed=(attempt.flags&why)!=why;
            attempt.flags|=why;
            ++attempt.attempts;
            __atomic_add_fetch(hes_present_counts+1,1u,__ATOMIC_RELAXED);
            if(why&HesPendingFrame::Busy)__atomic_add_fetch(hes_present_counts+2,1u,__ATOMIC_RELAXED);
            if(why&HesPendingFrame::Writer)__atomic_add_fetch(hes_present_counts+3,1u,__ATOMIC_RELAXED);
            if(why&HesPendingFrame::DuringCopy)__atomic_add_fetch(hes_present_counts+4,1u,__ATOMIC_RELAXED);
            __atomic_store_n(hes_present_counts+5,attempt.attempts,__ATOMIC_RELAXED);
            __atomic_store_n(hes_present_counts+6,why,__ATOMIC_RELAXED);
            // A busy submit lock can defer almost every frame. Preserve
            // the first occurrence of each cause and prolonged stalls
            // without displacing the sampled trios from the USB log.
            static unsigned seenHolds=0;
            const bool firstCause=(seenHolds&why)!=why;
            seenHolds|=why;
            const bool sampled=hessample::sampleTrio(copyId);
            const bool prolonged=attempt.attempts>=8 && !(attempt.attempts&(attempt.attempts-1));
            if(firstCause || (sampled && (changed || attempt.attempts==1)) || prolonged){
                char line[96];
                snprintf(line,sizeof line,"MARK HOLD %u %x %x %x %x/%x %x/%x",copyId,attempt.initial[0],
                         attempt.flags,s.stamp.id,unsigned(targets),unsigned(targets>>32),
                         s.info.ring_done[0],s.info.ring_done[1]);
                hes_record(line);
            }
            hesPending=attempt;
            OSSafeReleaseNULL(source);
            timedKickDeferred=true;
            armVsync();
        };
        HesRead hesRead=hesQuery();
        if(hesRead.blocked() || (!hesRead.known && attempt.required)){
            hesDefer(hesRead,attempt.required?attempt.required:attempt.global,HesPendingFrame::Recheck);
            return;
        }
        const auto hesTargets=hesRead.pending(attempt.global,
            attempt.epoch==hesRead.info.recovery_epoch?attempt.required:0);
        if(hesTargets){
            attempt.flags|=HesPendingFrame::Writer;
            if(!attempt.global)attempt.flags|=HesPendingFrame::Late;
            if(!hesRead.stamp.id || (hesRead.info.flags&1))attempt.flags|=HesPendingFrame::Fallback;
            if(!hes_retry_writer(unsigned(hesTargets),unsigned(hesTargets>>32),hesRetry)){
                hesDefer(hesRead,hesTargets,HesPendingFrame::Writer);
                return;
            }
            // Never infer a stable source from completion of an older pair.
            // Budget one writer wait at most. New work yields to vblank.
            attempt.flags|=HesPendingFrame::Waited;
            const auto latest=hesQuery();
            if(latest.blocked() || latest.pending(0) || (hesRead.known && (!latest.known ||
               latest.info.recovery_epoch!=hesRead.info.recovery_epoch))){
                hesDefer(latest,latest.pending(0),HesPendingFrame::Recheck);
                return;
            }
            hesRead=latest;
        }
        const auto &info=hesRead.info;
        const auto generation=hesRead.generation;
        const auto software=hesRead.software;
        const bool known=hesRead.known;
        const bool hesSample=copyId && copyId<=256 && (copyId<=8 || !(copyId&(copyId-1)));
        const bool hesAudit=hesSample || (copyId && copyId<=256 && hes_offline_frames());
        char hesFenceRow[96]={};
        if(hesAudit){
            const char *result=!hesWired?"unwired":!hesFirst?"no-key":!known?"unknown":
                (info.flags&1)?"fallback":(info.flags&6)?"pending":"no-match";
            char msg[96];
            snprintf(msg,sizeof(msg),"MARK SRC %u %s f=%x target=%x/%x done=%x/%x",copyId,result,
                info.flags,info.surf_target[0],info.surf_target[1],info.ring_done[0],info.ring_done[1]);
            if(hesSample)hes_record(msg);
            if(known && hesSample){
                snprintf(msg,sizeof(msg),"MARK GEN %u epoch=%x gen=%x sub=%x hw=%x sw=%x reset=%x",
                    copyId,unsigned(generation>>32),unsigned(generation),info.global_submitted,
                    info.global_retired,software,info.recovery_epoch);
                hes_record(msg);
            }
            uint32_t irq[6]={};
            hes_adreno840_irq_diag(irq);
            snprintf(hesFenceRow,sizeof(hesFenceRow),"%s GEN %X SUB %X HW %X SW %X IRQ %X",
                result,unsigned(generation),info.global_submitted,info.global_retired,software,irq[2]);
            if(hesSample && (copyId==1 || !(copyId&(copyId-1)) || irq[2])){
                snprintf(msg,sizeof(msg),"MARK IRQ %u n=%x seen=%x fatal=%x cp=%x prot=%x mask=%x",
                    copyId,irq[0],irq[1],irq[2],irq[3],irq[4],irq[5]);
                hes_record(msg);
            }
        }
        __atomic_store_n(hes_present_counts+5,0u,__ATOMIC_RELAXED);
        hesCopies=copyId;
        // A CPU slot is still private here. Drop it if the producer changed
        // the backing while it was being converted. The queue owns the head.
        auto hesStable=[&](bool beforeConvert=false){
            if(beforeConvert && (!hesRead.known || !hesRead.stamp.id))return true;
            auto after=hesQuery();
#ifdef HES_GUARDED_SCANOUT
            if(!beforeConvert && hesRead.known && hesRead.stamp.id &&
               hesLength==1440ull*2304*8 && primary && nativeFull && half){
                // A fresh snapshot must still pass the complete comparison
                // below. Neither a timeout nor a writer change can be waived.
                after.retryFinal(attempt,[](){IOSleep(1);},hesQuery);
            }
#endif
            // During the full PoC sync the GPU can have replaced the
            // source already. A failed try-lock is not evidence of that.
            // The required post-copy check still runs in either case.
            if(beforeConvert && !after.known)return true;
            if(hesRead.unchanged(after))return true;
            --hesCopies;
            if(beforeConvert){
                static unsigned rejected=0;
                ++rejected;
                if(rejected && !(rejected&(rejected-1))){
                    char line[80];
                    snprintf(line,sizeof line,"MARK DPU PRECHECK %x %x",copyId,rejected);
                    hes_record(line);
                }
            }
            hesDefer(after,after.pending(0),beforeConvert?HesPendingFrame::DuringSync:
                                                        HesPendingFrame::DuringCopy);
            return false;
        };
        (void)hesStable;
