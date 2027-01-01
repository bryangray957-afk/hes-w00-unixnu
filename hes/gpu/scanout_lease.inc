// This can only reject a direct attempt. Never wait on the submitter,
// advance completion, change the proof, or inspect a producer unlocked.
extern "C" __attribute__((target("no-neon"))) bool hes_scanout_no_writer(){
    if(!__atomic_load_n(&g.published,__ATOMIC_ACQUIRE) || !g.lock || !IOLockTryLock(g.lock))
        return false;
    // Keep separate scalar loads under g.lock. Apple's arm64e compiler
    // can combine even the short-circuit expression into a vector mask.
    const volatile HesScanoutGuard &state=hesScanout;
    const bool empty=g.published && g.submit && g.wake_lock && !g.retire_in_flight &&
#ifdef HES_QUEUED_SCANOUT
        !state.prior[0].frame && !state.prior[1].frame &&
#endif
        !state.proof && !state.draft && !state.live[0] && !state.live[1] && !state.live[2] &&
        state.reason<=HesScanoutGuard::NoWriter;
    IOLockUnlock(g.lock);
    return empty;
}
extern "C" void hes_record(const char *);
// Called before programming either direct slot. PTEs are built from a
// prepared descriptor. They are never accessed by the GPU after this call.
extern "C" unsigned hes_scanout_claim(unsigned slot,const uint64_t *ptes,unsigned n,
                                        void *timer,uint32_t *id)
{
    if(slot>=HesScanoutGuard::Leases || !ptes || !HesScanoutGuard::framePages(n) || !id || !timer ||
       !__atomic_load_n(&g.published,__ATOMIC_ACQUIRE) || !g.submit || !g.wake_lock)
        return HesScanoutGuard::NotExact;
    // Serialize the final check with the submitter, as in the YLP atomic
    // handoff. A conflicting writer drops this lock before waiting on the
    // display. Never wait for a hardware fence while owning this lock here.
    IOLockLock(g.lock);
    unsigned rc=HesScanoutGuard::InFlight;
    if(!g.published || !g.submit || g.retire_in_flight){
        IOLockUnlock(g.lock);
        return rc;
    }
    const auto page=[&](unsigned i){return ptes[i]&0xfffffffff000ULL;};
    const uint64_t a=page(0),b=page(n/2),c=page(n-1);
    NativeAdrenoSurfaceFenceInfo info{};
#ifdef HES_QUEUED_SCANOUT
    bool earlier=false;
    hesScanout.promote();
#endif
    bool audited=hesScanout.auditedTail!=0;
    if(!hesScanout.proof){
        rc=hesScanout.reason?hesScanout.reason:unsigned(HesScanoutGuard::NoWriter);
    }else if(g.submit->surfaceFenceProgress(a,b,c,&info) && !(info.flags&7)){
        const auto s=hesSurfaceHistory.read(a,b,c,uint64_t(n)*4096,info.recovery_epoch);
#ifdef HES_QUEUED_SCANOUT
        if(s.id && !info.flags && !s.ring && s.issued[0]!=hesScanout.proof->fence){
            earlier=hesScanout.selectWriter(s.issued[0],info.recovery_epoch,n);
            audited=hesScanout.auditedTail!=0;
        }
#endif
        const auto &proof=*hesScanout.proof;
        if(!s.id || !hesScanout.matchesHistory(s.uncertain,info.global_submitted) ||
           s.issued[proof.ring]!=proof.fence || (audited && info.flags))rc=HesScanoutGuard::Changed;
        else rc=hesScanout.claim(slot,ptes,n,info.recovery_epoch,info.global_submitted,
                                 info.global_retired,info.ring_done,timer);
        if(!rc)*id=s.id;
    }
#ifdef HES_QUEUED_SCANOUT
    hesScanout.promote();
    static unsigned queued;
    const bool queuedNote=!rc && earlier && !(queued++&63u);
#endif
    static unsigned trimmed;
    const bool note=!rc && info.global_submitted!=info.global_retired && !(trimmed++&63u);
    static unsigned carried;
    const bool auditNote=!rc && audited && !(carried++&127u);
    IOLockUnlock(g.lock);
#ifdef HES_QUEUED_SCANOUT
    if(queuedNote)hes_record("MARK DPU TAIL queued");
#endif
    if(auditNote)hes_record("MARK DPU TAIL audit");
    if(note)hes_record("MARK DPU TAIL direct");
    return rc;
}
extern "C" bool hes_scanout_requested(unsigned slot)
{
    IOLockLock(g.lock);
    const bool requested=slot<HesScanoutGuard::Leases && hesScanout.live[slot] && hesScanout.live[slot]->requested;
    IOLockUnlock(g.lock);
    return requested;
}
extern "C" void hes_scanout_release(unsigned slot)
{
    IOLockLock(g.lock);
    const bool wake=hesScanout.release(slot);
    IOLockUnlock(g.lock);
    if(wake)native_adreno_scanout_released();
}
extern "C" void hes_scanout_detach(void *timer)
{
    if(!g.lock || !timer)return;
    IOLockLock(g.lock);
    if(hesScanout.timer==timer)hesScanout.timer=nullptr;
    IOLockUnlock(g.lock);
}
static bool hesScanoutBusy(uint64_t key)
{
    return (key&HesScanoutGuard::Tag)?hesScanout.busy(key):native_adreno_scanout_busy(key);
}
