// SPDX-License-Identifier: BSD-2-Clause-Patent
// One GLINK client, two independent receive queues, workers and DMA regions.
// No allocations, register accesses or blocking locks in either callback.
static AudioCtx *inputRx;
static void captureLinkDown() {
    if(auto *q=__atomic_load_n(&inputRx,__ATOMIC_ACQUIRE)){
        __atomic_store_n(&q->adspUp,0u,__ATOMIC_RELEASE);
        wakeAudio(q);
    }
}
static void captureAnswer(const ArAnswer &ans) {
    auto *q=__atomic_load_n(&inputRx,__ATOMIC_ACQUIRE);
    if(!q || !__atomic_load_n(&q->adspUp,__ATOMIC_ACQUIRE))return;
    IOSimpleLockLock(q->rxSpin);
    if(q->rxCount<32){
        q->rxRing[(q->rxHead+q->rxCount)%32]=ans;
        ++q->rxCount;
    }
    IOSimpleLockUnlock(q->rxSpin);
    wakeAudio(q);
}
