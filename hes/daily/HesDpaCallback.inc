// The playback, capture and DPTX graphs use disjoint return ports. Only
// a per-boot context is published here. Client memory never reaches GLINK.
static AudioCtx *dpaRx;
static void dpaLinkDown(){
    if(auto *a=__atomic_load_n(&dpaRx,__ATOMIC_ACQUIRE)){
        __atomic_store_n(&a->adspUp,0u,__ATOMIC_RELEASE);
        wakeAudio(a);
    }
}
static void dpaAnswer(const ArAnswer &ans){
    auto *a=__atomic_load_n(&dpaRx,__ATOMIC_ACQUIRE);
    if(!a || !__atomic_load_n(&a->adspUp,__ATOMIC_ACQUIRE))return;
    IOSimpleLockLock(a->rxSpin);
    if(a->rxCount<32){
        a->rxRing[(a->rxHead+a->rxCount)%32]=ans;
        ++a->rxCount;
    }
    IOSimpleLockUnlock(a->rxSpin);
    wakeAudio(a);
}
