// SPDX-License-Identifier: BSD-2-Clause-Patent
// A display mode number belongs to exactly one published list. Consume
// requests only in that generation. Neither IOMFB gate nor DPU lock can
// be held across the AUX/training mutex.
int hes_dp_select_mode(uint32_t,uint32_t);
int hes_dp_select_mode(uint32_t index,uint32_t expected)
{
    struct dp4 *d=__atomic_load_n(&dp,__ATOMIC_ACQUIRE);
    if(!d)return -EBUSY;
    for(unsigned i=0;i<16;i++){
        const unsigned generation=__atomic_load_n(&d->lgen,__ATOMIC_ACQUIRE);
        if(generation&1u)continue;
        const bool up=d->lk.up;
        const unsigned n=d->lk.n_modes;
        const unsigned seq=d->lk.seq;
        const unsigned mode=index<n && index<ICELAND_DP_MODES ? d->lmap[index] : ~0u;
        __atomic_thread_fence(__ATOMIC_ACQUIRE);
        if(generation!=__atomic_load_n(&d->lgen,__ATOMIC_RELAXED))continue;
        if(!up || (expected && seq!=expected))return -EBUSY;
        if(mode>=ICEDP_MODES_MAX)return -EINVAL;
        uint64_t old=__atomic_load_n(&d->req,__ATOMIC_ACQUIRE);
        const uint64_t next=((uint64_t)seq<<32)|mode;
        if((old>>32)!=seq)return -EBUSY;
        if(__atomic_compare_exchange_n(&d->req,&old,next,false,__ATOMIC_RELEASE,__ATOMIC_RELAXED))
            return 0;
        if((old>>32)!=seq)return -EBUSY;
    }
    return -EBUSY;
}
int iceland_dp_set_mode(uint32_t index){return hes_dp_select_mode(index,0);}

unsigned hes_dp_copy_edid(uint32_t,uint8_t *,unsigned);
unsigned hes_dp_copy_edid(uint32_t seq,uint8_t *out,unsigned size){
    struct dp4 *d=__atomic_load_n(&dp,__ATOMIC_ACQUIRE);
    if(!d || !out || !seq)return 0;
    const unsigned g=__atomic_load_n(&d->lgen,__ATOMIC_ACQUIRE);
    if((g&1u) || !d->lk.up || d->lk.seq!=seq)return 0;
    const unsigned n=d->eblocks;
    if(!n || n>4 || size<n*128)return 0;
    // While the DPU owns the published link, s3_release waits for it
    // before reading a new EDID into the same controller.
    memcpy(out,d->edid,n*128);
    __atomic_thread_fence(__ATOMIC_ACQUIRE);
    return g==__atomic_load_n(&d->lgen,__ATOMIC_RELAXED)?n*128:0;
}
