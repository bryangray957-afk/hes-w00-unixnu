"""v30. Move already retired compositor texture clears out of the frame."""
from hes_baldur import OBJC, ROOT, replace

STAMP='a840-ws-retired-fill-v1'
SWITCH='HES_DISABLE_READY_TEXTURES'


def verify_owner(src):
    backend=src/'rust/backend-xnu-adreno/src/lib.rs'
    text=backend.read_text()
    anchor='    pub fn bo_cpu_ptr(&self, token: NmResourceToken) -> Option<(*mut u8, usize)> {'
    backend.write_text(replace(text,anchor,'''    pub fn hes_can_prepare_texture(&self, tok: NmResourceToken, base: usize, size: u64) -> bool {
        self.is_ws_process && base!=0 && self.bos.get(&tok.id).is_some_and(|bo|
            bo.token==tok && tok.kind==native_metal_schema::ResourceKind::Texture2D as u16 &&
            bo.as_generation==self.address_space_generation && bo.hes_checked_wc && !bo.is_imported &&
            bo.cpu_ptr==Some(base as *mut u8) && bo.size_bytes==size)
    }

'''+anchor))
    ffi=src/'rust/native-metal-v2-ffi/src/lib.rs'
    with ffi.open('a') as f:
        f.write('''
#[unsafe(no_mangle)]
pub extern "C" fn nm_hes_can_prepare_texture(
    dev: *mut NmV2Device, id: u64, generation: u32, kind: u16, flags: u16,
    base: usize, bytes: u64,
) -> i32 {
    guard_ffi(|| {
        if dev.is_null() || id==0 || base==0 || bytes==0 { return NM_V2_ERR_INVALID_ARG; }
        let d=unsafe { &*dev };
        // A background optimization never queues ahead of an active submit.
        let Ok(g)=d.inner.try_lock() else { return NM_V2_ERR_FAULT; };
        let tok=token_from_raw(id,generation,kind,flags);
        if g.is_view_token(id) || g.root_bo_token(tok)!=tok ||
            g.pending_bo_free_retries.iter().any(|t| *t==tok) ||
            !g.backend.hes_can_prepare_texture(tok,base,bytes) {
            return NM_V2_ERR_INVALID_ARG;
        }
        match g.registry.get_live(tok) {
            Ok(e) if e.active_leases==0 && e.state==metal_plan::ResourceLifecycleState::Live &&
                e.descriptor.gpu_addr.address_space_generation==g.backend.address_space_generation() =>
                NM_V2_OK,
            _ => NM_V2_ERR_INVALID_ARG,
        }
    })
}
''')


def pool(mm):
    header=(ROOT/'hes/gpu/HesReadyTexture.h').read_text().replace('#pragma once','')
    a='static inline uint64_t nm_v2_owned_tex_pool_idle_ttl_ns(void) {'
    mm=replace(mm,a,header+'''
extern "C" int32_t nm_hes_can_prepare_texture(NmV2Device *,uint64_t,uint32_t,uint16_t,uint16_t,uintptr_t,uint64_t);
static bool hesReadyEnabled(){
    static const bool enabled=[](){
        const char *e=getenv("HES_DISABLE_READY_TEXTURES");
        return !(e && *e && *e!='0') && nm_v2_is_window_server_proc();
    }();
    return enabled;
}

'''+a+'''
    if(hesReadyEnabled() && hesWsLive.load(std::memory_order_acquire) &&
       !nm_v2_is_xlarge_uma_macos())return HesReadyTexture::ttlNs;''')
    a='struct NMV2PooledOwnedBo {'
    i=mm.index(a)
    j=mm.index('\n};',i)
    mm=mm[:j]+'''
    bool hsPrepared=false, hsAttempted=false;'''+mm[j:]
    a='    uint64_t _idleOwnedTexBoBytes;'
    mm=replace(mm,a,a+'\n    HesReadyTexture _hsReady;')
    a='- (void)_reapPendingOwnedBos;'
    mm=replace(mm,a,'''- (void)_hesScheduleTextureFill;
- (void)_hesFillRetiredTextures;
'''+a)
    a='- (void)_reapPendingOwnedBos {'
    mm=replace(mm,a,(ROOT/'hes/gpu/ready_texture.inc').read_text()+'\n'+a)
    # Reserve the charge until the worker either returns or destroys its
    # detached entry. A pressure purge also cancels this reservation.
    for op in ['>=','<']:
        a='_idleOwnedTexBos.size() '+op+' kNMV2OwnedTexPoolMaxCount'
        mm=replace(mm,a,'_idleOwnedTexBos.size()+_hsReady.count() '+op+' kNMV2OwnedTexPoolMaxCount')
    a='const size_t maxCnt = isTex ? kNMV2OwnedTexPoolMaxCount : nm_v2_owned_pool_max_count();'
    mm=replace(mm,a,a.replace('kNMV2OwnedTexPoolMaxCount','(kNMV2OwnedTexPoolMaxCount-_hsReady.count())'))
    mm=replace(mm,'        idleTexDrop.swap(_idleOwnedTexBos);',
               '        _hsReady.purge();\n        idleTexDrop.swap(_idleOwnedTexBos);')
    # The direct retirement path and the batch reaper both enqueue only
    # after the driver confirms retirement and after unlocking the pool.
    start=mm.index('- (void)_reapPendingOwnedBos {')
    end=mm.index('- (uint64_t)_trimExpiredOwnedTexBosAtNs:',start)
    reap=mm[start:end]
    a='    std::vector<NMV2PooledOwnedBo> ready;'
    reap=replace(reap,a,'    bool hsArm=false;\n'+a)
    a='                    _idleOwnedTexBos.push_back(item);'
    reap=replace(reap,a,a+'\n                    hsArm |= HesReadyTexture::eligible(item);')
    a='    for (const NmV2ResourceInfo &r : toDestroy) {'
    reap=replace(reap,a,'    if(hsArm)[self _hesScheduleTextureFill];\n'+a)
    mm=mm[:start]+reap+mm[end:]
    start=mm.index('- (BOOL)_tryRecycleOwnedBo:(const NMV2PooledOwnedBo &)entry {')
    end=mm.index('- (void)_purgeOwnedBoPoolForFault:',start)
    recycle=mm[start:end]
    a='    for (const NmV2ResourceInfo &r : evicted) {'
    recycle=replace(recycle,a,'''    if(accepted && reusable && HesReadyTexture::eligible(stamped))
        [self _hesScheduleTextureFill];
'''+a)
    mm=mm[:start]+recycle+mm[end:]
    return mm


def reuse(mm):
    # Only the UBWC consumer may use the certificate. The worker zeros the
    # entire original allocation so a successful smaller redescription is
    # covered too. A failed redescription returns no token or certificate.
    mm=replace(mm,'outEpoch:(uint64_t *)outEpoch',
               'outEpoch:(uint64_t *)outEpoch\n                 readyBytes:(uint64_t *)readyBytes',2)
    mm=replace(mm,'outEpoch:&poolEpoch];','outEpoch:&poolEpoch readyBytes:nullptr];',4)
    mm=replace(mm,'outEpoch:&poolEpoch]) {','outEpoch:&poolEpoch readyBytes:&hsReadyBytes]) {')
    a='        BOOL gotBo = NO;\n        if (poolEligible &&\n            [st _popOwnedBoForKind:NM_RES_TEXTURE_2D'
    mm=replace(mm,a,'        uint64_t hsReadyBytes=0;\n'+a)
    a='    if (outEpoch) *outEpoch = 0ULL;'
    start=mm.index('- (BOOL)_popOwnedBoForKind:',mm.index('- (void)_reapPendingOwnedBos {'))
    end=mm.index('- (BOOL)_tryRecycleOwnedBo:',start)
    pop=mm[start:end]
    pop=replace(pop,a,a+'\n    if(readyBytes)*readyBytes=0;\n    uint64_t hsPrepared=0;')
    for token in ['e.', 'bestIt->']:
        a='poppedEpoch = '+token+'epoch;'
        pop=replace(pop,a,a+'\n            hsPrepared='+token+'hsPrepared ? '+token+'allocBytes : 0;')
    a='        if (outEpoch) *outEpoch = poppedEpoch;'
    pop=replace(pop,a,a+'\n        if(readyBytes && hsPrepared==poppedInfo.size_bytes)*readyBytes=hsPrepared;')
    mm=mm[:start]+pop+mm[end:]
    a='            HesParallelReset::run(info.cpu_ptr, (size_t)hsBytes, hsParallel && hsExact);'
    mm=replace(mm,a,'''            const bool hsReuse=hsExact && hsReadyBytes>=hsBytes && hsReadyBytes==info.size_bytes;
            if(!hsReuse) HesParallelReset::run(info.cpu_ptr, (size_t)hsBytes, hsParallel && hsExact);''')
    a='                if (hsExact && hesCa) hesCa->saved(hsBytes - ubwc.flag_total_bytes);'
    mm=replace(mm,a,a+'\n                if (hsReuse && hesCa) hesCa->readyBytes+=hsBytes;')
    return mm


def report(mm):
    # Only measure owned texture allocations observed on the main display
    # thread. Allocation is a subset of Resource. Report no handles or VAs.
    a='    uint64_t fillNs=0, traffic=0;'
    mm=replace(mm,a,a+'\n    uint64_t readyBytes=0, allocNs=0;')
    a='static HesCaCost hesUpdateCost;'
    mm=replace(mm,a,'''template<class... Args>
static inline int32_t hesAllocTexture(Args... args){
    auto *c=hesCa;
    const auto t=c?clock_gettime_nsec_np(CLOCK_UPTIME_RAW):0;
    const auto rc=nm_v2_resource_alloc_ex(args...);
    if(c && hesCa==c)c->allocNs+=clock_gettime_nsec_np(CLOCK_UPTIME_RAW)-t;
    return rc;
}

'''+a)
    import re
    mm,n=re.subn(r'nm_v2_resource_alloc_ex\((?=\s*st->_dev, NM_RES_TEXTURE_2D,)', 'hesAllocTexture(', mm)
    if n<6:raise ValueError('check texture alloc wrappers')
    mm=replace(mm,'uint16_t words[20];','uint16_t words[22];')
    a='        v[19]=duration(cost.fillNs);'
    mm=replace(mm,a,a+'''
        v[20]=uint16_t((cost.readyBytes>>19)<511 ? cost.readyBytes>>19 : 511);
        v[21]=duration(cost.allocNs);''')
    mm=replace(mm,'for (unsigned i=0;i<20;++i)\n                                nm_hes_stage(port, uint16_t(0x0800',
               'for (unsigned i=0;i<22;++i)\n                                nm_hes_stage(port, uint16_t(0x0400')
    # The original 24 ms rate exhausted the frame ring during long drags.
    # Keep long CPU updates, sample repetitive GPU-only drains sparsely.
    a='        const unsigned rank=span>=30000000 ? 3 : span>=16000000 ? 2 :'
    mm=replace(mm,a,'''        const bool heavy=drain-begin>=10000000 || cost.readyBytes!=0;
        const unsigned rank=heavy && span>=30000000 ? 3 : heavy ? 2 :''')
    mm=replace(mm,'end-reported<(rank>=2?24000000u:80000000u)',
               'end-reported<(rank>=3?38000000u:rank==2?100000000u:360000000u)')
    return mm


def adapt(src):
    if not (src/'.hes-baldur-rev').is_file() or (src/'.git').exists():
        raise ValueError('expected isolated A840 stage')
    path=src/OBJC
    verify_owner(src)
    path.write_text(report(reuse(pool(path.read_text()))))
