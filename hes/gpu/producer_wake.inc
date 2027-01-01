// HES uses the GMU's single ordered ring, not the GOP preemption rings.
// g.lock covers both the pending check and the transition to a ready hint.
// The display owns the event source. It detaches under this lock before
// removing the source from its loop. Never retain a swap request here.
static IOInterruptEventSource *hesProducerSource;
static bool hesProducerReady;
static unsigned hesRetireEpoch;
extern "C" unsigned hesGmuRetiredFence();
static void hesNotifyProducer(bool ack);
// HFI completion and the CPU acquire pass can finish independently. These
// stamps only request another checked claim. They never prove retirement.
extern "C" uint64_t hes_scanout_progress(){
    const auto n=__atomic_load_n(&hesRetireEpoch,__ATOMIC_ACQUIRE);
    return (uint64_t(n)<<32)|hesGmuRetiredFence();
}
static void hesRetireReleased(){
    __atomic_add_fetch(&hesRetireEpoch,1u,__ATOMIC_RELEASE);
    hesNotifyProducer(g.published && g.submit && !g.submit->poisoned() && !g.submit->preemptDead());
}
extern "C" bool hes_scanout_watch(void *source,uint64_t beforeClaim) {
    if(!source || !__atomic_load_n(&g.published,__ATOMIC_ACQUIRE) || !g.lock)return false;
    IOLockLock(g.lock);
    // A completion may slip between the direct claim, the A2D probe and
    // installation of this watch. A following job can already be pending.
    // Recheck the original head in that case, even if the ring drained.
    const bool progressed=hes_scanout_progress()!=beforeClaim;
    const bool arm=!hesProducerSource && g.published && g.submit &&
                   !g.submit->poisoned() && !g.submit->preemptDead() &&
                   (progressed || g.retire_in_flight || hesGmuPending());
    if(arm){
        hesProducerSource=static_cast<IOInterruptEventSource *>(source);
        hesProducerReady=false;
        if(progressed)hesNotifyProducer(true);
    }
    IOLockUnlock(g.lock);
    return arm;
}
extern "C" bool hes_scanout_unwatch(void *source,bool readyOnly) {
    if(!source || !g.lock)return false;
    IOLockLock(g.lock);
    // A queued interrupt from an old timeout must not remove a newer watch.
    const bool match=hesProducerSource==source && (!readyOnly || hesProducerReady);
    if(match){
        hesProducerSource=nullptr;
        hesProducerReady=false;
    }
    IOLockUnlock(g.lock);
    return match;
}
static void hesNotifyProducer(bool ack) {
    if(!hesProducerSource || hesProducerReady)return;
    if(!ack){hesProducerSource=nullptr;return;}
    // A surface claim would fail while the worker has released g.lock for
    // acquireDeviceWrites. Wait for its explicit completion under g.lock.
    if(g.retire_in_flight)return;
    hesProducerReady=true;
    // Same deferred delivery as NativeLegacyDisplay::fenceWakeCallback.
    // This does not retire a surface or enter the display work loop inline.
    hesProducerSource->interruptOccurred(nullptr,nullptr,0);
}
