// SPDX-License-Identifier: BSD-2-Clause-Patent
// Qualcomm .117 DISPLAY_PORT-RX-0. No GP clock, I2S, ADC or speaker calls.
// Only this worker talks to AudioReach. The display worker owns all DP MMIO.
extern "C" void hes_dpa_notify(void);
struct DpaOutput {
    AudioCtx rx;
    IOLock *gate;
    HesDpaRing *user; // accessed only under gate, cleared by clientClose
    uint32_t serial;
    uint64_t request;
    unsigned busy,retired;
    hes::dpa::Queue queue;
    uint8_t packet[GPR_MAX_PACKET];
    int16_t scratch[HesDpaPeriod*2];
};
static DpaOutput *dpaDevice;
static unsigned dpaOffer,dpaEngine;
// Cumulative evidence survives a switch back from the dock to the host
// cable. Only the playback worker updates these counters.
static uint32_t dpaStreams,dpaCompletions,dpaFaults,dpaError;
static void dpaLog(int stage,unsigned value=0,unsigned n=0){
    char line[80];
    snprintf(line,sizeof line,"MARK DAILY DPAUDIO %d %u %u",stage,value,n);
    hes_record(line);
}
static DpaOutput *dpaGet(){return __atomic_load_n(&dpaDevice,__ATOMIC_ACQUIRE);}
static uint32_t dpaSink(){return __atomic_load_n(&dpaOffer,__ATOMIC_ACQUIRE);}
static uint64_t dpaCurrent(DpaOutput *d){return __atomic_load_n(&d->request,__ATOMIC_ACQUIRE);}
static bool dpaAvailable(DpaOutput *d){
    return d && !__atomic_load_n(&d->retired,__ATOMIC_ACQUIRE) &&
        __atomic_load_n(&d->rx.adspUp,__ATOMIC_ACQUIRE);
}
// Caller holds gate. Never use a writable client field to authorize playback.
static void dpaCancelLocked(DpaOutput *d){
    __atomic_store_n(&d->request,0ull,__ATOMIC_RELEASE);
    if(auto *u=d->user){
        __atomic_store_n(&u->stream,0u,__ATOMIC_RELEASE);
        __atomic_store_n(&u->ready,0u,__ATOMIC_RELEASE);
    }
}
static bool dpaHandle(HesDpaRing *r,unsigned action){
    auto *d=dpaGet();
    if(!r || !d)return false;
    IOLockLock(d->gate);
    bool valid=dpaAvailable(d);
    if(action==0 && valid && !d->user){
        d->user=r;
        __atomic_store_n(&r->attached,dpaSink(),__ATOMIC_RELEASE);
    }else if(d->user==r && (action==1 || action==3)){
        dpaCancelLocked(d);
        if(action==3)d->user=nullptr;
        valid=true;
    }else if(action==2 && valid && d->user==r && !dpaCurrent(d) && dpaSink()){
        const uint32_t sink=dpaSink();
        if(!++d->serial)++d->serial;
        __atomic_store_n(&r->consumed,0ull,__ATOMIC_RELEASE);
        __atomic_store_n(&r->produced,0ull,__ATOMIC_RELEASE);
        __atomic_store_n(&d->request,(uint64_t(sink)<<32)|d->serial,__ATOMIC_RELEASE);
        __atomic_store_n(&r->stream,d->serial,__ATOMIC_RELEASE);
    }else valid=false;
    IOLockUnlock(d->gate);
    if(valid)wakeAudio(&d->rx);
    return valid;
}

struct DpaSession {
    DpaOutput &d;
    AudioCtx &a;
    const uint64_t key;
    unsigned status=0;
    bool device=false,stream=false,prepared=false,started=false,unknown=false;
    uint32_t periods=0;
    bool wanted()const{
        return key && dpaAvailable(&d) && dpaCurrent(&d)==key && dpaSink()==uint32_t(key>>32) &&
            __atomic_load_n(&dpaEngine,__ATOMIC_ACQUIRE)==uint32_t(key>>32);
    }
    uint32_t token(){if(!++a.token)++a.token;return a.token;}
    bool command(uint32_t op,unsigned len,bool unwind=false){
        if(!unwind && !wanted())return false;
        status=0;
        if(len && gprCmd(&a,len,d.packet,op,&status))return true;
        if(status==~0u)unknown=true;
        return false;
    }
    bool graph(uint32_t op,bool unwind=false){
        uint32_t ids[2]={HesDpaDevice,HesDpaPlayback};
        if(unwind && stream){ids[0]=HesDpaPlayback;ids[1]=HesDpaDevice;}
        return command(op,ar_graph_command_list(d.packet,sizeof d.packet,HesDpaPort,
            token(),op,ids,stream?2:1),unwind);
    }
    int open(){
        using namespace hes::dpa;
        static_assert(kDmaBytes==2*window && kSlots*kPeriodBytes<=window);
        static_assert(kLowDmaPa+2*window==hes::mic::pa);
        auto *p=d.packet;
        const auto cap=sizeof d.packet;
        constexpr ArFormat fmt={HesDpaRate,16,2};
        a.memHandle=0;
        a.dspAddr=(kLowDmaPa+window)|(1ULL<<32);
        if(!command(AR_OP_MEM_MAP,ar_map(p,cap,HesDpaPort,token(),a.dspAddr,window))){
            if(unknown || !wanted() || !status)return -1;
            a.dspAddr=kLowDmaPa+window;
            if(!command(AR_OP_MEM_MAP,ar_map(p,cap,HesDpaPort,token(),a.dspAddr,window)))return -1;
        }
        if(!command(AR_OP_GRAPH_OPEN,hes_dpa_open(p,cap,token(),0)))return -2;
        device=true;
        if(!command(AR_OP_SET_CFG,hes_dpa_config(p,cap,token())))return -3;
        if(!command(AR_OP_GRAPH_OPEN,hes_dpa_open(p,cap,token(),1)))return -4;
        stream=true;
        if(!command(AR_OP_SET_CFG,ar_config_playback_stream_ids(p,cap,HesDpaPort,token(),
            HesDpaDec,HesDpaCnv,&fmt)))return -5;
        if(!command(AR_OP_SET_CFG,ar_config_playback_shmem_id(p,cap,HesDpaPort,token(),
            HesDpaShmem,&fmt)))return -6;
        if(!graph(AR_OP_GRAPH_PREPARE))return -7;
        prepared=true;
        if(!graph(AR_OP_GRAPH_START))return -8;
        started=true;
        return 0;
    }
    bool writePeriod(){
        using namespace hes::dpa;
        IOLockLock(d.gate);
        const int frames=wanted() && d.user?d.queue.read(d.user,d.scratch):-1;
        IOLockUnlock(d.gate);
        if(frames<0 || !wanted())return false;
        const uint32_t id=d.queue.issue();
        if(!id)return false;
        unsigned offset=(id%slots)*bytes;
        memcpy(a.dmaVa+offset,d.scratch,bytes);
        cacheClean(a.dmaVa+offset,bytes);
        auto len=ar_write_endpoint(d.packet,sizeof d.packet,HesDpaPort,id,HesDpaShmem,
                                    a.dspAddr+offset,a.memHandle,bytes);
        return wanted() && len && gprSend(&a,d.packet,len);
    }
    int pump(){
        using namespace hes::dpa;
        d.queue.reset();
        for(unsigned i=0;i<depth;i++)if(!writePeriod())return -9;
        uint64_t last=nowMs();
        while(wanted()){
            const unsigned seen=audioSeen(&a);
            if(nowMs()-last>350)return -10;
            ArAnswer r{};
            if(!nextAnswer(&a,r,0)){
                if(wanted())waitPlayback(&a,seen,20);
                continue;
            }
            int n=d.queue.done(r,a.dspAddr,a.memHandle);
            if(n<0){status=r.status;return -11;}
            if(!n)continue;
            last=nowMs();
            __atomic_fetch_add(&dpaCompletions,1u,__ATOMIC_RELAXED);
            if(!periods++){
                __atomic_fetch_add(&dpaStreams,1u,__ATOMIC_RELAXED);
                IOLockLock(d.gate);
                if(d.user && wanted())__atomic_store_n(&d.user->ready,uint32_t(key),__ATOMIC_RELEASE);
                IOLockUnlock(d.gate);
                dpaLog(3,uint32_t(key>>32),depth);
            }
            if(!writePeriod())return -12;
        }
        return 0;
    }
    bool close(){
        using namespace hes::dpa;
        bool ok=true;
        if((started || prepared) && !graph(AR_OP_GRAPH_STOP,true))ok=false;
        const bool closed=!device || graph(AR_OP_GRAPH_CLOSE,true);
        // If either endpoint may still be live, quarantine its window for
        // the rest of the boot. Never unmap beneath an outstanding write.
        if(!closed || unknown)return false;
        if(a.memHandle && !command(AR_OP_MEM_UNMAP,ar_unmap(d.packet,sizeof d.packet,
            HesDpaPort,token(),a.memHandle),true))return false;
        a.memHandle=0;
        for(unsigned i=0;i<window;i+=8)*reinterpret_cast<volatile uint64_t *>(a.dmaVa+i)=0;
        memset(d.scratch,0,sizeof d.scratch);
        return ok;
    }
};
static void dpaWorker(void *context,wait_result_t){
    auto *d=static_cast<DpaOutput *>(context);
    // prepareDpa holds this gate until both callback routing and the
    // client entry point are live. A failed thread start publishes neither.
    IOLockLock(d->gate);
    IOLockUnlock(d->gate);
    auto *a=&d->rx;
    uint32_t announced=0;
    while(dpaAvailable(d)){
        const auto seen=audioSeen(a);
        const uint32_t offer=dpaSink();
        if(announced!=offer){
            announced=offer;
            hes_dpa_notify();
        }
        uint64_t key=dpaCurrent(d);
        if(!key || __atomic_load_n(&dpaEngine,__ATOMIC_ACQUIRE)!=uint32_t(key>>32)){
            if(audioSeen(a)==seen && assert_wait(event_t(&a->wakeSeq),THREAD_UNINT)==THREAD_WAITING){
                if(audioSeen(a)!=seen)(void)clear_wait(current_thread(),THREAD_AWAKENED);
                else (void)thread_block(THREAD_CONTINUE_NULL);
            }
            continue;
        }
        __atomic_store_n(&d->busy,1u,__ATOMIC_SEQ_CST);
        DpaSession session{*d,*a,key};
        int rc=session.open();
        if(!rc)rc=session.pump();
        const auto err=session.status;
        bool failed=rc && session.wanted();
        const bool closed=session.close();
        if(!closed)__atomic_store_n(&d->retired,1u,__ATOMIC_RELEASE);
        IOLockLock(d->gate);
        const bool removed=key==dpaCurrent(d);
        if(removed || !closed)dpaCancelLocked(d);
        if(!closed && d->user)__atomic_store_n(&d->user->attached,0u,__ATOMIC_RELEASE);
        IOLockUnlock(d->gate);
        __atomic_store_n(&d->busy,0u,__ATOMIC_RELEASE);
        if(removed && closed)hes_dpa_notify();
        if(!closed || failed){
            __atomic_store_n(&dpaError,!closed?13u:uint32_t(-rc),__ATOMIC_RELAXED);
            __atomic_fetch_add(&dpaFaults,1u,__ATOMIC_RELEASE);
        }
        dpaLog(!closed?-13:failed?rc:4,err,session.periods);
    }
    IOLockLock(d->gate);
    dpaCancelLocked(d);
    if(d->user)__atomic_store_n(&d->user->attached,0u,__ATOMIC_RELEASE);
    IOLockUnlock(d->gate);
    hes_dpa_notify();
    thread_terminate(current_thread());
}
static void prepareDpa(AudioCtx *play){
    auto *d=static_cast<DpaOutput *>(IOMalloc(sizeof(DpaOutput)));
    if(!d){dpaLog(-14);return;}
    memset(d,0,sizeof *d);
    d->gate=IOLockAlloc();
    d->rx.rxSpin=IOSimpleLockAlloc();
    d->rx.dmaVa=play->dmaVa+hes::dpa::window;
    d->rx.glinkCh=play->glinkCh;
    d->rx.adspUp=1;
    thread_t thread=nullptr;
    if(d->gate)IOLockLock(d->gate);
    if(!d->gate || !d->rx.rxSpin || kernel_thread_start(dpaWorker,d,&thread)!=KERN_SUCCESS){
        if(d->gate){IOLockUnlock(d->gate);IOLockFree(d->gate);}
        if(d->rx.rxSpin)IOSimpleLockFree(d->rx.rxSpin);
        IOFree(d,sizeof *d);
        dpaLog(-15);return;
    }
    thread_deallocate(thread);
    __atomic_store_n(&dpaRx,&d->rx,__ATOMIC_RELEASE);
    if(!__atomic_load_n(&play->adspUp,__ATOMIC_ACQUIRE))dpaLinkDown();
    __atomic_store_n(&dpaDevice,d,__ATOMIC_RELEASE);
    IOLockUnlock(d->gate);
    dpaLog(1,dpaSink(),0);
}
