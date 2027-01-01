// SPDX-License-Identifier: BSD-2-Clause-Patent
// Reuse Baldur's EDID 1.x + CTA + DisplayID I/VII parser. Keep Iceland's
// established/standard DMT entries, range policy and training fallback.
static void s3_edid_modes(void)
{
    struct icedp_modelist *l=&dp->ml;
    const uint8_t *e=dp->edid;
    const uint32_t max_tmds=l->tmds_max_khz;
    const uint32_t n=hes_dp_timings(e,dp->eblocks*128,dp->timings,HES_EDID_TIMINGS);
    ml_begin();
    bzero(&l->count,sizeof(*l)-__builtin_offsetof(struct icedp_modelist,count));
    l->version=ICEDP_MODES_VERSION;
    l->tmds_max_khz=max_tmds;
    l->chosen=l->preferred=~0u;
    dp->mlost=0;
    l->placeholder=(e[8]==0x63 && e[9]==0x18) || (!(e[10]|e[11]) && !(e[21]|e[22]));
    for(uint32_t i=0;i<n;i++){
        const struct BaldurDpTiming *t=&dp->timings[i];
        struct icedp_mode m={0};
        m.w=t->width; m.h=t->height;
        m.hfp=t->h_front_porch; m.hsw=t->h_sync_width;
        m.vfp=t->v_front_porch; m.vsw=t->v_sync_width;
        m.htot=m.w+m.hfp+m.hsw+t->h_back_porch;
        m.vtot=m.h+m.vfp+m.vsw+t->v_back_porch;
        m.pclk_khz=t->pclk_khz;
        m.flags=(t->hsync_pos?0:ICEDP_M_HNEG)|(t->vsync_pos?0:ICEDP_M_VNEG);
        m.src=ICEDP_S_CTA_DTD;
        // Only an actual first DTD in block zero may set this preference.
        if(!i && (e[54]|e[55]) && (e[71]&0xf8)==0x18 && !e[69] && !e[70] &&
           m.pclk_khz==10u*(e[54]|(unsigned)e[55]<<8) &&
           m.w==(e[56]|(e[58]&0xf0)<<4) && m.h==(e[59]|(e[61]&0xf0)<<4)){
            m.flags|=ICEDP_M_PREFERRED;
            m.src=ICEDP_S_DTD;
            l->preferred=l->count;
        }
        madd(&m);
    }
    for(uint32_t d=54;d<126;d+=18){
        if(e[d]|e[d+1]|e[d+2])continue;
        if(e[d+3]==0xfd){
            const uint32_t off=e[19]>=4 ? e[d+4] : 0;
            l->range_vmin=e[d+5]+((off&1)?255:0);
            l->range_vmax=e[d+6]+((off&2)?255:0);
            l->range_hmin_khz=e[d+7]+((off&4)?255:0);
            l->range_hmax_khz=e[d+8]+((off&8)?255:0);
            l->range_pclk_khz=e[d+9]*10000u;
        }else if(e[d+3]==0xfa){
            for(uint32_t k=5;k<17;k+=2)std2(e[d+k],e[d+k+1]);
        }
    }
    for(uint32_t k=38;k<54;k+=2)std2(e[k],e[k+1]);
    if(e[35]&0x80)btfind(720,400,70,0,ICEDP_S_EST);
    if(e[35]&0x20)btfind(640,480,60,0,ICEDP_S_EST);
    if(e[35]&0x01)btfind(800,600,60,0,ICEDP_S_EST);
    if(e[36]&0x08)btfind(1024,768,60,0,ICEDP_S_EST);
    ml_end();
}
