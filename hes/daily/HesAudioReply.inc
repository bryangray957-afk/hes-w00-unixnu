// SPDX-License-Identifier: BSD-2-Clause-Patent
// Use Sheng's GPR identity matcher with the HES speaker endpoint and DMA ring.
// A delayed response from the previous command must never start a new graph.
static bool playbackReply(AudioCtx *a,const ArAnswer &r) {
    return r.kind==ArWriteDone && r.opcode==AR_OP_WRITE_DONE && r.token &&
           r.src_domain==GPR_DOMAIN_ADSP && r.dst_domain==GPR_DOMAIN_APPS &&
           r.src_port==AR_IID_PLAY_SHMEM && r.dst_port==kPort &&
           (r.status || (r.handle==a->memHandle && r.handle &&
                         r.address==a->dspAddr+uint64_t(r.token%kSlots)*kPeriodBytes));
}
static bool drainingReply(AudioCtx *a,const ArAnswer &r) {
    if(a->running || !a->inFlight || !playbackReply(a,r) ||
       !a->playback.complete(r.token))return false;
    --a->inFlight;
    native_audio_stats[5]=native_audio_stats[5]+1;
    return true;
}
static bool gprCmd(AudioCtx *a,uint32_t n,const uint8_t *pkt,uint32_t op,
                   uint32_t *outStatus=nullptr) {
    const bool ready=op==GPR_OP_APM_GET_SPF_STATE;
    const uint32_t response=op==AR_OP_MEM_MAP?AR_OP_MEM_MAP_DONE:
        op==AR_OP_PRM_REQUEST?AR_OP_PRM_REQUEST_DONE:
        op==AR_OP_PRM_RELEASE?AR_OP_PRM_RELEASE_DONE:
        ready?GPR_OP_APM_SPF_STATE:GPR_OP_BASIC_RESULT;
    GprCommand expected{};
    if(outStatus)*outStatus=~0u;
    if(!n || !__atomic_load_n(&a->adspUp,__ATOMIC_ACQUIRE) ||
       gpr_command_init(&expected,pkt,n,response)!=GprOk || expected.opcode!=op ||
       !gprSend(a,pkt,n))return false;
#if HES_MIC_INPUT
    // Bound rollback when a microphone request has been revoked. Speaker
    // start-up retains its existing, longer DSP settle timeout.
    const bool capture=a==__atomic_load_n(&inputRx,__ATOMIC_ACQUIRE)
        || a==__atomic_load_n(&dpaRx,__ATOMIC_ACQUIRE);
#else
    constexpr bool capture=false;
#endif
    const uint64_t end=nowMs()+(capture?500:(ready?500:2000));
    ArAnswer ans{};
    for(;;){
        const auto now=nowMs();
        if(now>=end || !__atomic_load_n(&a->adspUp,__ATOMIC_ACQUIRE) ||
           !nextAnswer(a,ans,uint32_t(end-now)))return false;
        if(drainingReply(a,ans))continue;
        const int matched=ar_answer_matches(&expected,&ans);
        if(matched==GprUnmatched)continue;
        if(!capture)native_audio_stats[1]=int32_t(ans.status);
        if(ready && matched==GprMatchedResponse)return ans.status==1;
        if(ans.status){
            if(outStatus)*outStatus=ans.status;
            return false;
        }
        // A basic success contains neither a DMA mapping nor the SPF state.
        if(matched==GprMatchedBasic && (op==AR_OP_MEM_MAP || ready))continue;
        if(op==AR_OP_MEM_MAP){
            if(!ans.handle)return false;
            a->memHandle=ans.handle;
        }
        if(outStatus)*outStatus=0;
        return true;
    }
}
static bool dspReady(AudioCtx *a) {
    uint8_t b[GPR_HEADER_BYTES];
    for(unsigned i=0;i<100 && __atomic_load_n(&a->adspUp,__ATOMIC_ACQUIRE);++i){
        const GprPacket pkt={.dst_domain=GPR_DOMAIN_ADSP,.src_domain=GPR_DOMAIN_APPS,
            .src_port=kPort,.dst_port=GPR_PORT_APM,.token=++a->token,.opcode=GPR_OP_APM_GET_SPF_STATE};
        const auto n=gpr_encode(b,sizeof b,&pkt,nullptr,0);
        if(gprCmd(a,n,b,pkt.opcode))return true;
        IOSleep(100);
    }
    return false;
}
