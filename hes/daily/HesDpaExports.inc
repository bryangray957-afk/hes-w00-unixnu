// The IOUserClient and DPTX0 workers only hand off state. They never
// program a graph, wait for an APM response, or map DMA into userland.
extern "C" bool hes_dpa_client(HesDpaRing *ring,unsigned action){
    return dpaHandle(ring,action);
}
extern "C" void hes_dpa_offer(uint32_t ticket){
    // Publish even if display enumeration precedes ADSP initialisation.
    auto *d=dpaGet();
    if(!d){
        __atomic_store_n(&dpaOffer,ticket,__ATOMIC_SEQ_CST);
        if(!(d=dpaGet()))return;
    }
    IOLockLock(d->gate);
    dpaCancelLocked(d);
    if(d->user)__atomic_store_n(&d->user->attached,dpaAvailable(d)?ticket:0u,__ATOMIC_RELEASE);
    __atomic_store_n(&dpaOffer,ticket,__ATOMIC_RELEASE);
    IOLockUnlock(d->gate);
    wakeAudio(&d->rx);
    dpaLog(ticket?2:0,ticket,0);
}
extern "C" bool hes_dpa_wanted(uint32_t ticket){
    auto *d=dpaGet();
    if(!ticket || ticket!=dpaSink() || !dpaAvailable(d) || uint32_t(dpaCurrent(d)>>32)!=ticket)return false;
    IOLockLock(d->gate);
    const bool ready=d->user && uint32_t(dpaCurrent(d)>>32)==ticket &&
        __atomic_load_n(&d->user->produced,__ATOMIC_ACQUIRE)!=0;
    IOLockUnlock(d->gate);
    return ready;
}
extern "C" bool hes_dpa_busy(){
    auto *d=dpaGet();
    return d && __atomic_load_n(&d->busy,__ATOMIC_SEQ_CST)!=0;
}
extern "C" void hes_dpa_engine(uint32_t ticket){
    __atomic_store_n(&dpaEngine,ticket,__ATOMIC_RELEASE);
    if(auto *d=dpaGet())wakeAudio(&d->rx);
}

extern "C" void hes_dpa_report(){
    char line[94];
    const uint32_t faults=__atomic_load_n(&dpaFaults,__ATOMIC_ACQUIRE);
    snprintf(line,sizeof line,"MARK DAILY DPAHIST %u %u %u %u",
        __atomic_load_n(&dpaStreams,__ATOMIC_RELAXED),__atomic_load_n(&dpaCompletions,__ATOMIC_RELAXED),
        faults,__atomic_load_n(&dpaError,__ATOMIC_RELAXED));
    hes_record(line);
}
