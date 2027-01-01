// SPDX-License-Identifier: BSD-2-Clause-Patent
// HES .117 AMIC1. AudioReach never receives a buffer belonging to the HAL.
// The service grants at most one input session. Stop/close revokes the
// session and wipes the shared ring immediately, before graph teardown.
struct Capture {
    AudioCtx rx;
    IOLock *gate;
    IOBufferMemoryDescriptor *client;
    uint64_t next,epoch;
    bool retired,sharedVotes;
};
static Capture *inputDevice;

static void inputLog(int step,uint32_t value=0,uint32_t periods=0){
    char line[82];
    snprintf(line,sizeof line,"MARK DAILY MIC %d %u %u",step,value,periods);
    hes_record(line);
}
static bool linkReady(Capture *c){return __atomic_load_n(&c->rx.adspUp,__ATOMIC_ACQUIRE)!=0;}
static bool inputReady() {
    auto *c=__atomic_load_n(&inputDevice,__ATOMIC_ACQUIRE);
    return c && linkReady(c) && !__atomic_load_n(&c->retired,__ATOMIC_ACQUIRE);
}
static bool lit(){return !__atomic_load_n(&hes_panel_dark,__ATOMIC_ACQUIRE);}
static HesMicRing *samples(IOBufferMemoryDescriptor *m){
    return static_cast<HesMicRing *>(m->getBytesNoCopy());
}
static void revokeLocked(Capture *c){
    if(!c->client)return;
    __atomic_store_n(&c->epoch,0,__ATOMIC_RELEASE);
    hes_mic_reset(samples(c->client),0);
    c->client->release();
    c->client=nullptr;
}
static bool inputRequest(IOBufferMemoryDescriptor *m,bool start){
    auto *c=__atomic_load_n(&inputDevice,__ATOMIC_ACQUIRE);
    if(!c || !m || m->getLength()!=HesMicBytes || !samples(m))return false;
    bool ok=false;
    IOLockLock(c->gate);
    if(!start){
        if(c->client==m)revokeLocked(c);
        ok=true;
    }else if(lit() && inputReady() && (!c->client || c->client==m)){
        if(!c->client){
            if(++c->next==0)++c->next;
            m->retain();c->client=m;
            hes_mic_reset(samples(m),c->next);
            __atomic_store_n(&c->epoch,c->next,__ATOMIC_RELEASE);
        }
        ok=true;
    }
    IOLockUnlock(c->gate);
    wakeAudio(&c->rx);
    return ok;
}

struct CaptureRun {
    Capture &c;
    AudioCtx &a;
    uint64_t epoch;
    hes::mic::Reads reads{};
    uint32_t status=0,periods=0;
    bool clock=false,device=false,stream=false,hardware=false,front=false,back=false;
    bool lost=false;
    HesCodecVotes votes{};
    auto vote(){
        return [this](unsigned block,bool on){
            return cmd(on?AR_OP_PRM_REQUEST:AR_OP_PRM_RELEASE,
                       ar_prm_vote(pkt,sizeof pkt,AR_PRM_IID,token(),block,on),!on);
        };
    }
    uint8_t pkt[GPR_MAX_PACKET]{};
    explicit CaptureRun(Capture &state,uint64_t id):c(state),a(state.rx),epoch(id){}
    bool wanted()const {
        return lit() && linkReady(&c) && epoch==__atomic_load_n(&c.epoch,__ATOMIC_ACQUIRE);
    }
    uint32_t token(){
        // The shared PRM service has the same source port in both directions.
        a.token=hes::mic::tag|((a.token+1u)&~hes::mic::tag);
        return a.token;
    }
    bool cmd(unsigned op,uint32_t n,bool cleanup=false){
        if((!cleanup && !wanted()) || !linkReady(&c))return false;
        bool ok=gprCmd(&a,n,pkt,op,&status);
        if(!ok && status==~0u)lost=true; // unknown DSP ownership, never recycle this DMA
        return ok;
    }
    bool graph(uint32_t op,uint32_t id,bool cleanup=false){
        return cmd(op,ar_graph_command(pkt,sizeof pkt,hes::mic::port,token(),op,id),cleanup);
    }
    bool fill(){
        while(reads.used<HesMicDepth){
            if(!wanted())return false;
            const auto id=token();
            const uint64_t addr=a.dspAddr+uint64_t(reads.tail())*hes::mic::bytes;
            const auto n=ar_read(pkt,sizeof pkt,hes::mic::port,id,addr,a.memHandle,hes::mic::bytes);
            if(!n || !reads.submit(id) || !gprSend(&a,pkt,n))return false;
        }
        return true;
    }
    // The mapping is write-combining. Never share these PFNs with the user.
    void eraseDma(){
        for(unsigned i=0;i<kDmaBytes;i+=8)
            *reinterpret_cast<volatile uint64_t *>(a.dmaVa+i)=0;
        __asm__ volatile("dsb sy":::"memory");
    }
    int begin(){
        using namespace hes::mic;
        static_assert(pa==kLowDmaPa+kDmaBytes && pa+kDmaBytes==0xafd20000ULL);
        if(!wanted())return -1;
        if(!a.dmaVa){
            if(!mapRegion(pa,kDmaBytes,a.dmaWin,kIOMapWriteCombineCache))return -2;
            a.dmaVa=reinterpret_cast<uint8_t *>(a.dmaWin.va);
        }
        eraseDma();
        // With no resident speaker graph, hold MACRO and DCODEC only for
        // the duration of an authorized recording. Never set up I2S here.
        if(!votes.acquire(c.sharedVotes,vote()))return -24;
        if(!cmd(AR_OP_PRM_REQUEST,ar_prm_clock(pkt,sizeof pkt,AR_PRM_IID,token(),
                AR_CLK_TX_CORE_MCLK,19200000u)))return -3;
        clock=true;
        a.dspAddr=pa|(1ULL<<32);
        if(!cmd(AR_OP_MEM_MAP,ar_map(pkt,sizeof pkt,port,token(),a.dspAddr,kDmaBytes))){
            if(lost || !wanted() || !status)return -4;
            a.dspAddr=pa;
            if(!cmd(AR_OP_MEM_MAP,ar_map(pkt,sizeof pkt,port,token(),pa,kDmaBytes)))return -4;
        }
        if(!cmd(AR_OP_GRAPH_OPEN,ar_open_mic_device(pkt,sizeof pkt,port,token())))return -5;
        device=true;
        if(!cmd(AR_OP_GRAPH_OPEN,ar_open_capture_stream(pkt,sizeof pkt,port,token())))return -6;
        stream=true;
        if(!wanted())return -7;
        hardware=true;
        const int rc=hes_mic_hw_prepare();
        if(rc){status=uint32_t(-rc);return -7;}
        constexpr ArFormat fmt={HesMicRate,16u,1u};
        if(!cmd(AR_OP_SET_CFG,ar_config_mic_device(pkt,sizeof pkt,port,token(),&fmt,1u<<2)))return -8;
        if(!graph(AR_OP_GRAPH_PREPARE,AR_SG_MIC) || !wanted())return -9;
        if(hes_mic_hw_start_dec())return -10; // still muted
        if(!cmd(AR_OP_SET_CFG,ar_config_capture_stream(pkt,sizeof pkt,port,token(),&fmt)))return -11;
        if(!graph(AR_OP_GRAPH_PREPARE,AR_SG_CAPTURE) || !graph(AR_OP_GRAPH_START,AR_SG_CAPTURE))return -12;
        front=true;
        if(!graph(AR_OP_GRAPH_START,AR_SG_MIC))return -13;
        back=true;
        if(!fill())return -14;
        IOLockLock(c.gate);
        const bool live=wanted();
        if(live)hes_mic_hw_set_mute(0);
        IOLockUnlock(c.gate);
        return live?0:-15;
    }
    int serve(){
        ArAnswer r{};
        auto last=nowMs();
        uint64_t start=0;
        while(wanted()){
            // A close or sleep during a lost DMA interrupt is bounded too.
            if(nowMs()-last>550)return -16;
            if(!nextAnswer(&a,r,20))continue;
            int match=reads.claim(r,a.dspAddr,a.memHandle);
            if(match<0){status=r.status;return -17;}
            if(!match)continue;
            uint32_t off,n;
            while(reads.pop(off,n)){
                __asm__ volatile("dmb oshld":::"memory");
                if(!periods){
                    uint64_t ticks=0;
                    nanoseconds_to_absolutetime(uint64_t(n)*1000000000ULL/HesMicRate,&ticks);
                    const auto now=mach_absolute_time();
                    start=now>ticks?now-ticks:1;
                }
                IOLockLock(c.gate);
                bool ok=wanted() && c.client && hes_mic_publish(samples(c.client),epoch,start,
                         reinterpret_cast<const int16_t *>(a.dmaVa+off),n);
                IOLockUnlock(c.gate);
                if(!ok)return wanted()?-18:0;
                last=nowMs();
                if(++periods==2){hes_mic_hw_hpf_settle();inputLog(3,0,periods);}
            }
            if(!fill())return wanted()?-19:0;
        }
        return 0;
    }
    bool end(){
        bool ok=linkReady(&c);
        if(hardware && ok)hes_mic_hw_set_mute(1);
        if(back && !graph(AR_OP_GRAPH_STOP,AR_SG_MIC,true))ok=false;
        if(front && !graph(AR_OP_GRAPH_STOP,AR_SG_CAPTURE,true))ok=false;
        if(hardware){
            if(!linkReady(&c)){hes_mic_hw_lost();ok=false;}
            else if(!hes_mic_hw_stop())ok=false;
        }
        if(stream && !graph(AR_OP_GRAPH_CLOSE,AR_SG_CAPTURE,true))ok=false;
        if(device && !graph(AR_OP_GRAPH_CLOSE,AR_SG_MIC,true))ok=false;
        if(a.memHandle){
            if(!cmd(AR_OP_MEM_UNMAP,ar_unmap(pkt,sizeof pkt,hes::mic::port,token(),a.memHandle),true))ok=false;
            else {a.memHandle=0;eraseDma();}
        }
        if(clock && !cmd(AR_OP_PRM_RELEASE,ar_prm_clock(pkt,sizeof pkt,AR_PRM_IID,token(),
                   AR_CLK_TX_CORE_MCLK,0),true))ok=false;
        // A rejected graph command does not cancel an independent
        // codec vote. Do not issue further PRM traffic to a lost DSP,
        // or release the speaker graph's borrowed votes.
        if(!lost && linkReady(&c) && !votes.release(vote()))ok=false;
        return ok && !lost;
    }
};

static void inputWorker(void *arg,wait_result_t){
    auto &c=*static_cast<Capture *>(arg);
    auto &q=c.rx;
    for(;;){
        const auto seen=audioSeen(&q);
        if(!linkReady(&c))break;
        const uint64_t epoch=__atomic_load_n(&c.epoch,__ATOMIC_ACQUIRE);
        if(!epoch){
            if(assert_wait(event_t(&q.wakeSeq),THREAD_UNINT)==THREAD_WAITING) {
                if(seen!=audioSeen(&q))(void)clear_wait(current_thread(),THREAD_AWAKENED);
                else (void)thread_block(THREAD_CONTINUE_NULL);
            }
            continue;
        }
        CaptureRun run(c,epoch);
        int rc=run.begin();
        if(!rc){inputLog(2,HesMicRate,HesMicDepth);rc=run.serve();}
        bool canceled=!run.wanted();
        const unsigned result=run.status;
        const bool clean=run.end();
        IOLockLock(c.gate);
        if(!clean)__atomic_store_n(&c.retired,true,__ATOMIC_RELEASE);
        if(!clean || epoch==__atomic_load_n(&c.epoch,__ATOMIC_ACQUIRE))revokeLocked(&c);
        IOLockUnlock(c.gate);
        inputLog(!clean?-20:(!rc || canceled)?4:rc,result,run.periods);
        if(!clean)break;
    }
    IOLockLock(c.gate);
    __atomic_store_n(&c.retired,true,__ATOMIC_RELEASE);
    revokeLocked(&c);
    IOLockUnlock(c.gate);
    thread_terminate(current_thread());
}

static void prepareInput(AudioCtx *play,bool sharedVotes){
    auto *c=static_cast<Capture *>(IOMalloc(sizeof(Capture)));
    if(!c){inputLog(-21);return;}
    memset(c,0,sizeof(*c));
    c->gate=IOLockAlloc();
    c->rx.rxSpin=IOSimpleLockAlloc();
    if(!c->gate || !c->rx.rxSpin){
        if(c->rx.rxSpin)IOSimpleLockFree(c->rx.rxSpin);
        if(c->gate)IOLockFree(c->gate);
        IOFree(c,sizeof *c);
        inputLog(-21);return;
    }
    c->sharedVotes=sharedVotes;
    c->rx.token=hes::mic::tag;
    c->rx.glinkCh=play->glinkCh;
    c->rx.adspUp=1;
    thread_t thread=nullptr;
    if(kernel_thread_start(inputWorker,c,&thread)!=KERN_SUCCESS){
        IOSimpleLockFree(c->rx.rxSpin);IOLockFree(c->gate);IOFree(c,sizeof *c);
        inputLog(-22);return;
    }
    thread_deallocate(thread);
    // From here on GLINK can retain this receive target until shutdown.
    __atomic_store_n(&inputRx,&c->rx,__ATOMIC_RELEASE);
    if(!__atomic_load_n(&play->adspUp,__ATOMIC_ACQUIRE))captureLinkDown();
    __atomic_store_n(&inputDevice,c,__ATOMIC_RELEASE);
    inputLog(1,0,0);
}
