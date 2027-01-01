static void testBorrow(const std::string &arg){
    if(arg=="guard-proof"){proofTests();return;}
    NativeLegacyDisplay d{};
    d.hesStartFlipTimer(&d.loop);
    assert(d.loop.active==2);
    OSObject obj[3];
    IOMemoryDescriptor mem[3];
    for(auto &m:mem)m.length=HalfBytes;
    auto gpu=[&](unsigned i){
        TestGpu m{{{mem[i].pa,mem[i].length}}};
        m.length=mem[i].length;
        return m;
    };
    unsigned id=0;
    auto offer=[&](unsigned i){
        produce(gpu(i));
        return hes_dpu_borrow(obj+i,mem+i,d.hesLeaseTimer,&id);
    };
    auto &g=hesScanout;
    auto &s=guardCounters;
    auto request=[&](unsigned i){
        g.begin();
        assert(!g.writer(gpu(i),true) && g.busy(g.blocked));
        d.hesLeaseFired(&d,d.hesLeaseTimer);
    };
    auto poll=[&](){
        d.transferred=true;
        d.hesSubmission={d.head,nullptr,d.seq,Bytes,0,mach_absolute_time(),0,0,0,false};
        d.hesPollFlip();
    };
    auto advance=[](){
        regs[M+Flush]=0;++regs[F];++regs[M+Dsi[0]+0xa4];regs[T]+=160000;
    };
    regs[M+Dsi[0]+0x2b4]=refresh::single;
    regs[M+Dsi[0]+0xa4]=60;
    overlap.verified=true;
#ifdef HES_GPU_PRESENT
    if(arg.find("guard-a2d")==0){
        useGpu=true;
        const bool half=arg.find("bgra")==std::string::npos;
        mem[0].length=half?HalfBytes:Bytes;
        assert(!hes_dpu_gpu_copy(mem,!half,false));
        assert(!hes_dpu_gpu_copy(mem,half,true));
        refuseGpu=true;
        assert(!hes_dpu_gpu_copy(mem,half,false) && !queued.next && !flips && !gpuCopies);
        refuseGpu=false;
        if(arg.find("guard-a2d-mixed")==0){
            flips=64;
            for(auto &m:mem)m.length=half?HalfBytes:Bytes;
            unsigned direct=0,blit=0,priorLeaseMask=0;
            // All eight ordered triples of private/direct display images.
            constexpr unsigned pattern[]={0,0,0,1,0,1,1,1};
            for(unsigned k=0;k<48;++k){
                const unsigned old=front,held=overlap.held;
                unsigned live=0;
                for(unsigned i=0;i<3;++i)if(g.live[i])live|=1u<<i;
                if(k>=2){
                    assert(held && held!=old && rotationPair(half,priorLeaseMask));
                    assert(priorLeaseMask==live && !rotationPair(!half,priorLeaseMask));
                    assert(!overlap.waits);
                }
                const bool borrow=pattern[k%8];
                if(borrow){
                    assert(offer(direct%3));
                    ++direct;
                }else{
                    assert(hes_dpu_gpu_copy(mem+direct%3,half,false));
                    ++blit;
                }
                assert(queued.next && queued.next!=held && queued.next!=old);
                assert(queued.protectedSlot==held && !hes_dpu_poll(false));
                const auto target=queued.next;
                for(unsigned j=0;j<3;++j)if(live&(1u<<j))assert(g.live[j]);
                if(k==4 && arg=="guard-a2d-mixed-fault"){
                    stall=true;nowNs+=60000000;
                    assert(hes_dpu_poll(false)<0 && !gDpu.live);
                    for(unsigned j=0;j<3;++j)if(live&(1u<<j))assert(g.live[j]);
                    return;
                }
                advance();
                if(k==4 && arg=="guard-a2d-mixed-missed"){
                    ++regs[M+Dsi[0]+0xa4];
                    assert(!hes_dpu_poll(false) && overlap.held==held && front==old);
                    for(unsigned j=0;j<3;++j)if(live&(1u<<j))assert(g.live[j]);
                    advance();
                    assert(hes_dpu_poll(false)==1 && !overlap.held && front==target);
                    assert(!g.live[0] && !g.live[1] && !g.live[2]);return;
                }
                int status=hes_dpu_poll(false);
                if(!status && !k){advance();status=hes_dpu_poll(false);}
                assert(status==1 && front==target && owns(front,half));
                if(k)assert(overlap.held==old && !overlap.waits);
                else{advance();assert(releasePrevious());}
                for(unsigned j=2;j<kBorrowEnd;++j){
                    const auto &slot=slots[j];
                    assert(slot.leased==(front==addr(j) || overlap.held==addr(j)));
                    if(slot.leased)assert(g.live[slot.lease]);
                }
            }
            assert(!overlap.failed && !overlap.fullRotations && gpuCopies==blit);
            assert(overlap.directRotations==direct && overlap.privateRotations==blit-2);
            advance();hes_dpu_boot();
            assert(!g.live[0] && !g.live[1] && !g.live[2]);return;
        }
        if(arg=="guard-a2d-retry"){
            bool retry=false;
            producerBusy=true;
            assert(!hes_dpu_gpu_copy(mem,half,false,&retry) && retry && !queued.next);
            for(unsigned i=0;i<2;++i){
                d.timedKickDeferred=true;
                d.hesRetryProducer(d.head,true);
                assert(!d.hesProducerWake && !d.hesFlipTimer->armed && d.hesProducerAttempts==i);
                d.hesRetryProducer(d.head);
                d.hesRetryProducer(d.head);
                assert(d.hesProducerWake && d.hesProducerAttempts==i+1);
                d.tick();
                assert(d.kicks==i+1 && !d.timedKickDeferred && !d.hesProducerWake);
            }
            d.timedKickDeferred=true;
            d.hesRetryProducer(d.head);
            assert(!d.hesProducerWake && !d.hesFlipTimer->armed);
            ++d.seq;d.hesRetryProducer(d.head);
            ++d.seq;d.tick();
            assert(d.kicks==2 && d.timedKickDeferred);
            d.hesRetryProducer(d.head);
            d.hesCancelFlip();
            assert(!d.hesProducerWake && !d.hesFlipTimer->armed);
            producerBusy=false;refuseGpu=true;
            assert(!hes_dpu_gpu_copy(mem,half,false,&retry) && !retry);
            return;
        }
        if(arg.find("guard-a2d-rotate")==0){
            flips=64;
            for(unsigned k=0;k<12;++k){
                const unsigned old=front,held=overlap.held;
                const bool chain=k>=2;
                const unsigned slot=privateDpuSlot(k%3);
                if(chain){
                    unsigned leases=0;
                    assert(held && old!=held && rotationPair(half,leases) && !leases);
                    assert(!hes_dpu_borrow(obj,mem,d.hesLeaseTimer,&id));
                    assert(overlap.held==held && !overlap.waits);
                    if(k==2 && arg=="guard-a2d-rotate-refuse"){
                        refuseGpu=true;
                        assert(!hes_dpu_gpu_copy(mem,half,false) && !queued.next);
                        assert(extraUnavailable && front==old && overlap.held==held);
                        refuseGpu=false;
                        advance();
                        assert(hes_dpu_gpu_copy(mem,half,false) && queued.next==addr(0));
                        assert(!overlap.held && !queued.protectedSlot);
                        return;
                    }
                }
                assert(hes_dpu_gpu_copy(mem,half,false));
                assert(queued.next==addr(slot) && queued.next!=old && queued.next!=held);
                assert(queued.protectedSlot==(chain?held:0) && !hes_dpu_target());
                assert(!hes_dpu_poll(false) && front==old && overlap.held==held);
                if(k==2 && arg=="guard-a2d-rotate-fault"){
                    stall=true;nowNs+=60000000;
                    assert(hes_dpu_poll(false)<0 && !gDpu.live);
                    assert(!hes_dpu_gpu_copy(mem,half,false) && !queued.next);
                    return;
                }
                advance();
                if(k==2 && arg=="guard-a2d-rotate-missed"){
                    ++regs[M+Dsi[0]+0xa4];
                    assert(!hes_dpu_poll(false) && overlap.held==held && front==old);
                    advance();
                    assert(hes_dpu_poll(false)==1 && !overlap.held && front==addr(slot));
                    return;
                }
                int status=hes_dpu_poll(false);
                if(!status && k==0){advance();status=hes_dpu_poll(false);}
                assert(status==1 && front==addr(slot) && owns(front,half));
                if(k)assert(overlap.held==old && !overlap.waits);
                if(!k){advance();assert(releasePrevious());}
            }
            assert(gpuCopies==12 && !overlap.waits && !overlap.failed);
            assert(overlap.privateRotations==10 && !overlap.directRotations && !overlap.fullRotations);
            for(auto &m:gpuTarget)assert(m.pins==1);
            advance();
            assert(releasePrevious() && !overlap.held && offer(0));
            assert(queued.next==addr(2) && slots[kBorrowEnd].memory==gpuTarget+2);
            return;
        }
        for(unsigned k=0;k<3;++k){
            assert(hes_dpu_gpu_copy(mem,half,false));
            assert(!hes_dpu_gpu_copy(mem,half,false) && !hes_dpu_target());
            assert(queued.next==addr(k%2) && !slots[k%2].cpu && !hes_panic_bgra);
            d.transferred=true;
            d.hesSubmission={d.head,nullptr,++d.seq,Bytes,0,mach_absolute_time(),0,0,0,false,true};
            d.hesPollFlip();
            assert(d.completes==k && d.hesSubmission.request);
            if(arg=="guard-a2d-timeout"){
                stall=true;nowNs+=60000000;d.tick();
                assert(!d.completes && !d.kicks && d.timedKickDeferred && !s.latched && !copies);
                return;
            }
            advance();d.tick();
            if(d.hesSubmission.request){advance();d.tick();}
            assert(d.completes==k+1 && front==addr(k%2) && wide==half && owns(front,half));
            assert(!s.latched && !copies && !bgraReads && !timings && !hes_panic_bgra);
            advance();
        }
        assert(gpuCopies==3 && gpuTarget[0].pins==1 && gpuTarget[1].pins==1);
        flips=64;
        assert(offer(0) && g.live[0]);
        const auto key=g.live[0]->key;
        poll();advance();d.tick();
        if(d.hesSubmission.request){advance();d.tick();}
        assert(s.latched==1 && g.busy(key));
        advance();
        refuseGpu=true;
        request(0);
        assert(g.busy(key) && d.hesLeaseTimer->armed && !copies);
        refuseGpu=false;
        d.hesLeaseFired(&d,d.hesLeaseTimer);
        assert(!g.busy(key) && woken==1 && gpuCopies==4 && !copies && !bgraReads);
        assert(front==addr(0) && wide==half && owns(front,half));
        d.hesStopFlipTimer();
        return;
    }
#endif
    assert(!offer(0));
    assert(hes_dpu_commit(hes_dpu_target()));
    assert(hes_dpu_commit(hes_dpu_target()));
    if(arg.rfind("guard-view",0)==0){
        IOMemoryMap first{},other{};
        auto &v=d.hesCopyView;
        for(unsigned depth=0;depth<=9;++depth){
            auto *src=first.map();
            v.take(src,false,depth);
            assert(src && !v.pending);
            v.take(src,true,depth);
            if(depth>=2 && depth<=8){
                assert(!src && v.pending==&first);
                v.cancel();v.cancel();
            }else{assert(src && !v.pending);src->release();}
            assert(!first.refs);
        }
        first.creates=0;
        auto *src=first.map();
        v.take(src,true,2);
        assert(!src && first.refs==1);
        if(arg=="guard-view-reenter"){
            using Done=NativeLegacyDisplay::HesCopyView::Completion;
            {
                Done outer(v);
                auto *next=other.map();
                assert(next!=v.previous && v.previous==&first);
                v.take(next,true,3);
                {Done nested(v);assert(!v.pending && v.previous==&other && first.refs==1);}
                assert(!other.refs && v.previous==&first);
            }
        }else{
            if(arg=="guard-view-refuse")d.hesFlipTimer->refuse=true;
            if(arg=="guard-view" || arg=="guard-view-refuse")d.inside=&first;
            d.submit(hes_dpu_target());
            if(arg=="guard-view-stop")d.hesStopFlipTimer();
            else if(arg=="guard-view-cancel")d.hesCancelFlip();
            else if(arg!="guard-view-refuse"){
                assert(first.refs==1 && v.pending==&first && !v.previous);
                if(arg=="guard-view-stale")++d.seq;
                advance();d.tick();
                if(d.hesSubmission.request){advance();d.tick();}
            }
            if(d.inside){
                assert(d.completes==1 && v.pending==&first && first.refs==1);
                for(unsigned i=2;i<136;++i){
                    NativeLegacyDisplay::HesCopyView::Completion scope(v);
                    auto *next=first.map();
                    assert(v.previous==next);
                    v.take(next,true,2);
                }
                assert(first.creates==1 && first.refs==1);
                v.cancel();
            }else assert(!d.completes);
        }
        assert(!v.pending && !v.previous && !first.refs && !other.refs);
        return;
    }
    flips=64;
    if(arg=="guard-bgra" || arg=="guard-bgra-evict"){
        allowHalf=false;
        mem[0].length=mem[1].length=Bytes;
        produce(gpu(0));
        assert(!hes_dpu_borrow(obj+2,mem+2,d.hesLeaseTimer,&id));
        assert(!g.live[0] && !g.live[1] && !copies && !bgraReads);
        assert(offer(0) && g.live[0] && g.live[0]->pages==Pages && !s.warm);
        const auto key=g.live[0]->key;
        poll();
        advance();d.tick();
        if(d.hesSubmission.request){advance();d.tick();}
        assert(s.bgra==1 && s.latched==1 && g.busy(key) && !wide && !copies && !bgraReads);
        assert(owns(front) && !hes_panic_bgra && !slots[hes_dpu_front()].half);
        if(arg=="guard-bgra-evict"){
            request(0);
            assert(!g.busy(key) && bgraReads==1 && copies==1 && woken==1 && s.evicted==1);
        }else{
            advance();
            assert(offer(1));
            ++d.seq;
            poll();
            advance();d.tick();
            if(d.hesSubmission.request){advance();d.tick();}
            assert(s.bgra==2 && !wide && !copies && !bgraReads && !formatWrites);
            advance();hes_dpu_boot();
            assert(!g.busy(key) && !g.live[0] && !g.live[1]);
        }
        return;
    }
    if(arg.rfind("guard-source-",0)==0){
        g.begin();assert(g.unknown()); // no GPU source after the initial warmup
        const bool repeated=arg=="guard-source-repeat";
        for(unsigned i=0;i<(repeated?136u:1u);++i){
            const auto previous=front;
            auto *dst=hes_dpu_target();
            assert(dst && hes_dpu_submit(dst) && !hes_dpu_poll(false));
            advance();
            assert(hes_dpu_poll(false)==1 && overlap.held==previous && previous!=front);
            const auto slept=samples,watermark=writes;
            if(arg=="guard-source-gpu")produce(gpu(0));
            if(arg=="guard-source-reset")g.resetProof();
            probeBusy=arg=="guard-source-busy";
            assert(!hes_dpu_borrow(obj,mem,d.hesLeaseTimer,&id));
            if(probeBusy || arg=="guard-source-gpu" || arg=="guard-source-reset"){
                assert(samples>slept && !overlap.held && overlap.waits==1);
                return;
            }
            assert(samples==slept && writes==watermark && overlap.held==previous);
            assert(!mem->pins && !mem->queries && !g.live[0] && !g.live[1]);
            assert(!hes_dpu_submit(slots[previous==addr(1)].cpu));
            // Producer checks and cache maintenance take place here.
            if(arg!="guard-source-fast")advance();
            if(arg=="guard-source-fault"){
                regs[C+0x58]=2;
                assert(!hes_dpu_target() && !overlap.verified && overlap.failed==1);
                return;
            }
            auto *ready=hes_dpu_target();
            assert(ready && ready==slots[previous==addr(1)].cpu && !overlap.held);
            if(arg=="guard-source-fast")assert(samples>slept && overlap.waits==1);
            else assert(samples==slept && !overlap.waits);
        }
        assert(s.failed[1]==(repeated?136u:1u));
        return;
    }
    assert(!offer(0) && !g.live[0] && !offer(1) && !g.live[0]);
    assert(offer(0) && id==fence && g.live[0] && !g.live[1]);
    const uint64_t old=g.live[0]->key;
    assert(!wide && !overlap.armed && !hes_dpu_target() && !unbind(2));
    if(arg=="guard-timer")d.hesFlipTimer->refuse=true;
    poll();
    if(arg=="guard-timer"){
        assert(!d.hesFlipTimer->armed && d.completes==1 && g.busy(old));
        d.hesFlipTimer->refuse=false;
    }
    if(arg=="guard-rollback" || arg=="guard-timeout" || arg=="guard-fault"){
        if(arg=="guard-timeout")stall=true;
        if(arg=="guard-fault")regs[C+0x58]=2;
        if(arg!="guard-fault")nowNs+=60000000;
        d.tick();
        assert(!gDpu.live && !d.completes && d.kicks==1 && !copies && !timings);
        if(arg=="guard-rollback")assert(front==Panel && !g.busy(old));
        else assert(g.busy(old) && mem[0].pins==1);
        return;
    }
    if(arg=="guard-pending"){
        request(0);assert(d.hesLeaseWake && !copies && g.busy(old));
    }
    if(arg=="guard-stale")++d.seq;
    if(d.hesSubmission.request){
        advance();d.tick();assert(d.hesSubmission.request && g.busy(old));
        advance();d.tick();
    }
    if(arg=="guard-pending"){
        assert(!d.hesLeaseWake && copies==1 && !g.busy(old) && woken==1 && !wide);
        return;
    }
    assert(!timings && !copies && wide && front==addr(2) && owns(addr(2),true) && g.busy(old));
    if(arg=="guard-stale"){assert(d.kicks==1 && !d.completes);return;}
    assert(d.completes==1 && observed==1 && s.latched==1 && !hes_panic_bgra);
    if(arg=="guard-stop"){
        d.hesStopFlipTimer();
        assert(front==Panel && !g.busy(old) && detaches==1 && !d.loop.active);
        return;
    }
    if(arg=="guard-reset"){
        g.resetProof();assert(g.busy(old));hes_dpu_boot();assert(!g.busy(old));return;
    }
    if(arg=="guard-evict" || arg=="guard-nocopy"){
        copyOK=arg!="guard-nocopy";
        request(0);
        assert(!g.busy(old) && !wide && woken==1 && s.evicted==1 && copies==unsigned(copyOK));
        assert(copyOK?front==addr(0):front==Panel);
        return;
    }
    if(arg=="guard-cpu"){
        auto *a=hes_dpu_target();
        assert(a && g.busy(old) && !hes_dpu_submit(a) && hes_dpu_commit(a));
        assert(!wide && !g.busy(old) && !g.live[0]);return;
    }
    if(arg=="guard-recheck" || arg=="guard-recheck-evict"){
        // Dk0upx left FP16 at flips 194 and 198 and stayed in BGRA for
        // the rest of the boot. Exercise two runs plus a broken proof.
        for(unsigned pass=0;pass<2;++pass){
            if(!pass)flips=193;
            if(arg=="guard-recheck-evict")request(0);
            else assert(hes_dpu_commit(hes_dpu_target()));
            assert(!wide && allowHalf && !g.live[0] && !g.live[1] && s.recovering);
            const auto changes=formatWrites;
            const auto at=flips;
            if(!pass)assert(at==194);
            for(unsigned n=0;n<8;++n){
                assert(!offer(n%2) && !s.warm && s.recovering);
                assert(!offer(n%2) && flips==at+n); // retries are not flips
                assert(hes_dpu_commit(hes_dpu_target()) && !wide && allowHalf);
            }
            assert(!offer(0) && s.warm==1 && !s.recovering);
            g.resetProof();
            assert(!hes_dpu_borrow(obj,mem,d.hesLeaseTimer,&id) && !s.warm);
            assert(!offer(0) && !offer(1) && s.warm==2 && formatWrites==changes);
            assert(!g.live[0] && !g.live[1] && offer(0));
            poll();
            for(unsigned k=0;k<3 && d.hesSubmission.request;++k){advance();d.tick();}
            assert(wide && owns(addr(2),true) && g.live[0] && s.latched==pass+2);
            assert(s.returns==pass+1 && s.resumed==s.returns);
        }
        hes_dpu_boot();assert(!g.live[0] && !g.live[1]);return;
    }
    if(arg=="guard-overlap"){
        TestGpu interior{{{mem[1].pa,HalfBytes-4096},{mem[0].pa+409600,4096}},2};
        g.begin();assert(!g.writer(interior,true) && g.blocked==old);
        assert(hes_dpu_evict(nullptr)==mem && g.busy(old));return;
    }
    assert(offer(1) && g.live[0] && g.live[1] && g.busy(old));
    poll();
    if(arg=="guard-pace"){
        assert(queued.next && overlap.armed);
        const auto before=regs;
        const auto initial=queued.latch.first;
        queued.latch.first=overlap.start.ac;
        auto bracket=[](unsigned age){
            hesPace={nowNs,nowNs-age,nowNs-age+100000,overlap.start.stamp};
        };
        bracket(2000000);
        assert(hes_dpu_poll_us()==3800);
        queued.latch.first=~0u; // CTL still pending, same TE
        bracket(2000000);
        assert(hes_dpu_poll_us()==3800);
        queued.latch.first=overlap.start.ac;
        bracket(2000000);
        ++hesPace.stamp;
        assert(hes_dpu_poll_us()==1000); // implausible stamp delta
        hesPace.stamp=overlap.start.stamp+timing::ticks(cadenceHz);
        assert(hes_dpu_poll_us()==180); // TE just ahead of AC
        queued.latch.first=~0u;
        assert(hes_dpu_poll_us()==1000 && queued.latch.edgeRetries==1); // stale
        hesPace.observe(hesPace.stamp,nowNs,nowNs+1,cadenceHz);
        assert(hes_dpu_poll_us()==180); // CTL still pending
        assert(hes_dpu_poll_us()==1000 && queued.latch.edgeRetries==2);
        for(unsigned k=0;k<5;++k){
            bracket(8190000);
            assert(hes_dpu_poll_us()==(k<4?180:1000));
        }
        assert(queued.latch.fastPolls==6 && before==regs && !overlap.held);
        assert(g.live[0] && g.live[1] && g.busy(old) && d.completes==1);
        queued.latch.first=initial;
    }
    advance();d.tick();
    assert(overlap.held==addr(2) && d.completes==2 && g.busy(old) && wide);
#ifdef HES_GPU_PRESENT
    if(arg.find("guard-yield-")==0){
        useGpu=true;
        const auto slept=samples;
        auto *timer=d.hesLeaseTimer;
        if(arg=="guard-yield-refuse")timer->refuse=true;
        request(0);
        if(arg!="guard-yield-refuse"){
            assert(timer->armed && d.hesLeaseWake && d.hesLeasePolls==1);
            assert(samples==slept && g.busy(old) && !woken && overlap.held==addr(2));
            if(arg=="guard-yield-rotate"){
                assert(offer(2) && queued.protectedSlot==addr(2));
                poll();
                d.hesLeaseFired(&d,timer);
                assert(g.busy(old) && d.hesLeaseWake && !woken);
                advance();d.tick();
                assert(samples==slept && d.completes==3 && front==addr(4));
                assert(overlap.held==addr(3) && g.live[1] && g.live[2]);
                // A late timer for the retired slot must not wait on the new pair.
                d.hesLeaseFired(&d,timer);
                assert(overlap.held==addr(3) && samples==slept && !d.hesLeaseWake);
            }else if(arg=="guard-yield-stop"){
                d.hesStopFlipTimer();
                assert(!d.hesLeaseTimer && !d.hesLeaseWake);
            }else if(arg=="guard-yield-limit"){
                for(unsigned k=1;k<d.hesLeaseLimit;++k){
                    d.hesLeaseFired(&d,timer);
                    assert(g.busy(old) && !woken && samples==slept);
                }
                d.hesLeaseFired(&d,timer);
                assert(samples>slept);
            }else{
                assert(arg=="guard-yield-edge");
                advance();d.hesLeaseFired(&d,timer);
                assert(samples==slept);
            }
        }
        assert(!g.busy(old) && woken==1 && !copies && !gpuCopies && !d.hesLeasePolls);
        return;
    }
#endif
    if(arg.find("guard-direct-rotate")==0){
        const unsigned slept=samples;
        for(unsigned j=0;j<60;++j){
            const unsigned k=(j+2)%3,oldSlot=2+j%3;
            const auto prior=front,held=overlap.held;
            assert(held==addr(oldSlot) && slots[oldSlot].leased);
            const auto priorKey=g.live[slots[oldSlot].lease]->key;
            assert(offer(k) && queued.next==addr(k+2) && queued.protectedSlot==held);
            assert(g.live[0] && g.live[1] && g.live[2] && g.busy(priorKey));
            // Even a partial writer targeting the oldest page set must
            // sleep until the paired edge or a full post-flush observation.
            for(unsigned m=0;m<3;++m){
                g.begin();
                assert(!g.writer(gpu(m),false) && g.busy(g.blocked));
            }
            poll();
            assert(queued.next && g.busy(priorKey) && prior==front && overlap.held==held);
            if(arg=="guard-direct-rotate-timeout"){
                stall=true;nowNs+=60000000;d.tick();
                assert(!gDpu.live && g.busy(priorKey) && g.live[0] && g.live[1] && g.live[2]);
                return;
            }
            advance();
            if(arg=="guard-direct-rotate-missed"){
                ++regs[M+Dsi[0]+0xa4];d.tick();
                assert(queued.next && g.busy(priorKey) && overlap.held==held);
                advance();d.tick();
                assert(!g.busy(priorKey) && !overlap.held && front==addr(k+2));
                assert(!g.live[0] && !g.live[1] && g.live[2] && g.timer);
                hes_dpu_boot();assert(!g.live[2] && !g.timer);return;
            }
            d.tick();
            assert(!queued.next && !g.busy(priorKey) && !slots[oldSlot].leased);
            assert(overlap.held==prior && front==addr(k+2) && owns(front,true));
            assert(samples==slept && !overlap.waits && !overlap.failed && !copies);
        }
        assert(s.latched==62 && d.completes==62);
        assert(overlap.directRotations==60 && !overlap.privateRotations && !overlap.fullRotations);
        advance();hes_dpu_boot();
        assert(!g.live[0] && !g.live[1] && !g.live[2] && !g.timer);return;
    }
    if(arg=="guard-pace"){
        assert(!queued.next && hes_dpu_poll_us()==1000);
        advance();assert(releasePrevious() && !g.busy(old));return;
    }
    if(arg=="guard-previous"){
        request(0);assert(!g.busy(old) && woken==1 && !copies && wide && g.live[1]);return;
    }
    if(arg=="guard-late"){
        advance();assert(releasePrevious() && !g.busy(old));
        d.hesLeaseFired(&d,d.hesLeaseTimer);assert(!copies && wide);return;
    }
    advance();assert(releasePrevious() && !g.busy(old));
    assert(!g.live[0] && g.live[1] && !copies);
    if(arg=="guard-triple" || arg=="guard-triple-evict"){
        const auto hits=s.reused;
        for(unsigned j=0;j<513;++j){
            const unsigned k=(j+2)%3;
            assert(offer(k) && g.live[0] && g.live[1]);
            poll();advance();d.tick();
            assert(owns(addr(k+2),true) && slots[k+2].leased && s.latched==j+3);
            assert(overlap.held!=front && g.live[0] && g.live[1]);
            advance();assert(releasePrevious());
            assert(bool(g.live[0])!=bool(g.live[1]));
        }
        assert(s.reused==hits+512 && !copies);
        for(auto &m:mem)assert(m.queries==1 && m.pins==1);
        assert(offer(2));poll();advance();d.tick();advance();assert(releasePrevious());
        if(arg=="guard-triple-evict"){
            request(2);
            assert(copies==1 && !wide && !g.live[0] && !g.live[1]);
        }else{
            // Same surface and memory, a changed physical page in the
            // producer. No cached mapping may authorize that writer.
            auto wrong=gpu(0);wrong.spans_[0].physical+=4096;produce(wrong);
            assert(!hes_dpu_borrow(obj,mem,d.hesLeaseTimer,&id) && s.failed[Guard::NotExact]);
            assert(front==addr(4) && slots[4].leased);
        }
        hes_dpu_boot();assert(!g.live[0] && !g.live[1]);return;
    }
    const auto reused=s.reused;
    unsigned count=arg=="guard-stress"?512:arg=="guard-reuse"?2:1;
    for(unsigned j=0;j<count;++j){
        assert(offer(j%2));poll();advance();d.tick();advance();
        assert(d.completes==j+3 && !copies && !timings);
        assert(releasePrevious() && wide && owns(front,true));
    }
    assert(s.reused==reused+count && formatWrites==6);
    hes_dpu_boot();
    assert(!wide && front==Panel && !g.live[0] && !g.live[1] && !copies);
}
