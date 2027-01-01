// SPDX-License-Identifier: BSD-2-Clause-Patent
// Adapted from UniXNU-baldur R169b, package/BaldurAudio/wuji_audio.cpp.
// The RX callback and HAL requests must never wait for the playback thread.
static uint32_t audioSeen(AudioCtx *a) {
    return __atomic_load_n(&a->wakeSeq,__ATOMIC_ACQUIRE);
}
static void wakeAudio(AudioCtx *a) {
    __atomic_fetch_add(&a->wakeSeq,1u,__ATOMIC_RELEASE);
    thread_wakeup(event_t(&a->wakeSeq));
}
static void waitAudioUntil(AudioCtx *a,uint32_t seen,uint64_t deadline) {
    if(audioSeen(a)!=seen || mach_absolute_time()>=deadline)return;
    if(assert_wait_deadline(event_t(&a->wakeSeq),THREAD_UNINT,deadline)!=THREAD_WAITING)return;
    // A producer may have published between the first check and arming.
    if(audioSeen(a)!=seen)(void)clear_wait(current_thread(),THREAD_AWAKENED);
    else (void)thread_block(THREAD_CONTINUE_NULL);
}
static void waitPlayback(AudioCtx *a,uint32_t seen,unsigned ms) {
    uint64_t end=0;
    clock_interval_to_deadline(ms,kMillisecondScale,&end);
    waitAudioUntil(a,seen,end);
}
static bool nextAnswer(AudioCtx *a,ArAnswer &out,uint32_t waitMs) {
    uint64_t end=0;
    if(waitMs)clock_interval_to_deadline(waitMs,kMillisecondScale,&end);
    for(;;){
        const auto seen=audioSeen(a);
        IOSimpleLockLock(a->rxSpin);
        if(a->rxCount){
            out=a->rxRing[a->rxHead];
            a->rxHead=(a->rxHead+1u)%32u;
            --a->rxCount;
            IOSimpleLockUnlock(a->rxSpin);
            return true;
        }
        IOSimpleLockUnlock(a->rxSpin);
        if(!waitMs || mach_absolute_time()>=end ||
           !__atomic_load_n(&a->adspUp,__ATOMIC_ACQUIRE))return false;
        // A HAL wake must neither abandon a graph reply nor extend its deadline.
        waitAudioUntil(a,seen,end);
    }
}
