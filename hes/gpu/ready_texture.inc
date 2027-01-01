// One delayed worker per device, no per-BO dispatch blocks. During a
// rapid sequence, a just-retired allocation stays available to the UI.
- (void)_hesScheduleTextureFill {
    if(!hesReadyEnabled() || !hesWsLive.load(std::memory_order_acquire))return;
    NMV2_LOCK_RAW(_ownedBoPoolLock) {
        if(_ownedBoPoolClosing || !_hsReady.request())return;
    }
    __weak NMV2DeviceState *weakState=self;
    dispatch_after(dispatch_time(DISPATCH_TIME_NOW, HesReadyTexture::settleNs),
                   dispatch_get_global_queue(QOS_CLASS_UTILITY,0), ^{
        NMV2DeviceState *state=weakState;
        if(state)[state _hesFillRetiredTextures];
    });
}

- (void)_hesFillRetiredTextures {
    // Keep the owner alive until the last possible destroy, even when
    // memory pressure or a GPU fault purges the pool during a fill.
    const auto deadline=nm_v2_uptime_ns()+30000000ull;
    for(;;){
        NMV2PooledOwnedBo item{};
        uint64_t ticket=0;
        bool pending=false;
        bool claimed=false;
        NMV2_LOCK_RAW(_ownedBoPoolLock) {
            const auto now=nm_v2_uptime_ns();
            if(!_ownedBoPoolClosing && now<deadline)
                claimed=_hsReady.claim(_idleOwnedTexBos,now,_ownedBoPoolEpoch,item,ticket);
            if(!claimed){
                _hsReady.scheduled=false;
                if(!_ownedBoPoolClosing)for(const auto &e:_idleOwnedTexBos){
                    if(e.epoch==_ownedBoPoolEpoch && HesReadyTexture::eligible(e) &&
                       e.idleSinceNs<=now && now-e.idleSinceNs<HesReadyTexture::ttlNs){
                        pending=true;
                        break;
                    }
                }
            }
        }
        if(!claimed){
            if(pending)[self _hesScheduleTextureFill];
            break;
        }
        const auto &r=item.res;
        if(nm_hes_can_prepare_texture(_dev,r.token_id,r.token_generation,r.token_kind,r.token_flags,
                                   uintptr_t(r.cpu_ptr),item.allocBytes)==NM_V2_OK){
            HesReadyTexture::fill(r.cpu_ptr,size_t(item.allocBytes));
            item.hsPrepared=true;
        }
        bool kept=false;
        NMV2_LOCK_RAW(_ownedBoPoolLock) {
            kept=_hsReady.finish(_idleOwnedTexBos,_idleOwnedTexBoBytes,item,ticket,
                                 _ownedBoPoolEpoch,_ownedBoPoolClosing,nm_v2_uptime_ns());
        }
        if(!kept)nm_v2_resource_destroy(_dev,r.token_id,r.token_generation,r.token_kind,r.token_flags);
    }
}
