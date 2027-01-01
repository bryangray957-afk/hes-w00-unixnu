// SPDX-License-Identifier: BSD-2-Clause-Patent
// HES-W00 .117 msm_drm. A 0x800 PHY uses the v420 AUX/lane ops
// and the generic dp_catalog_ctrl_usb_reset for a DP-only assignment.
static const uint8_t hes_com_regs[6]={QC_MODE,QC_SWRST,QC_PWRDN,QC_SWI,QC_TYPEC,QC_RSTOVRD};

static void hes_com_barrier(void)
{
#if defined(__aarch64__) && !defined(HES_DP_REPLAY)
    __asm__ volatile("dsb sy" ::: "memory");
#else
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
#endif
}

static bool s2_phy(void)
{
    vm_offset_t q=dp->qmp;
    uint32_t g,a,c;
    if(!hes_current_connector() || !qmp_on(&g,&a,&c))return false;
    const uint32_t cfg=rd(dp->t60),pin=rd(dp->t60+4);
    delay(60);
    if((cfg&0x23cu) || pin==~0u || cfg!=rd(dp->t60) || pin!=rd(dp->t60+4) ||
       !hes_current_connector())return false;
    for(unsigned i=0;i<6;i++){
        dp->f_dpcom[i]=rd(q+hes_com_regs[i]);
        if(dp->f_dpcom[i]==~0u)return false;
    }
    // .117 dp_altmode_notify maps PAN 0/1 to CC1/CC2. In a shared
    // assignment the live USB PHY has already selected the physical pair.
    const unsigned rev=hes_ss?(pin&1u):((hes_mode>>8)&1u);
    const uint32_t side=2u|rev;
    if(hes_ss){
        if(dp->mux!=3 || (dp->f_dpcom[0]&3u)!=3u || (dp->f_dpcom[1]&1u) ||
           !(dp->f_dpcom[2]&1u) || (dp->f_dpcom[4]&3u)!=side ||
           (dp->f_dpcom[5]&15u))return false;
    }else if((dp->f_dpcom[0]&2u) || (dp->f_dpcom[5]&15u))return false;

    dp->f_pd=rd(q+QD_PD_CTL);
    dp->f_bias=rd(q+QD_BIAS);
    dp->f_auxmask=rd(q+QD_AUX_INTMASK);
    for(unsigned i=0;i<10;i++)dp->f_auxcfg[i]=rd(q+QD_AUX_CFG0+4*i);
    if(!hes_current_connector())return false;
    dp->w_phy=true;
    dp->rev=rev;
    if(!hes_ss){
        // .117 dp_catalog_ctrl_usb_reset 0x114c0..0x11650. Once
        // asserted, finish releasing reset even if HPD drops mid-sequence.
        wr(q+QC_RSTOVRD,0x0a);
        wr(q+QC_MODE,2);
        wr(q+QC_SWRST,1);
        hes_com_barrier();
        wr(q+QC_TYPEC,side);
        wr(q+QC_SWI,0);
        wr(q+QC_SWRST,0);
        wr(q+QC_PWRDN,1);
        wr(q+QC_RSTOVRD,0);
        hes_com_barrier();
    }
    for(unsigned i=0;i<6;i++)dp->e_com[i]=rd(q+hes_com_regs[i]);
    return (dp->e_com[0]&3u)==(hes_ss?3u:2u) && !(dp->e_com[1]&1u) &&
        (dp->e_com[2]&1u) && (dp->e_com[4]&3u)==side && !(dp->e_com[5]&15u) &&
        hes_current_connector();
}

static void s2_phy_undo(void)
{
    if(!dp->w_phy)return;
    vm_offset_t q=dp->qmp;
    wr(q+QD_PD_CTL,dp->f_pd);
    wr(q+QD_AUX_INTMASK,dp->f_auxmask);
    for(unsigned i=0;i<10;i++)wr(q+QD_AUX_CFG0+4*i,dp->f_auxcfg[i]);
    wr(q+QD_BIAS,dp->f_bias);
    // Do not touch any DP_COM register while PIPE is serving USB 3.
    if(!hes_ss){
        wr(q+QC_RSTOVRD,0x0a);
        wr(q+QC_SWRST,1);
        hes_com_barrier();
        wr(q+QC_MODE,dp->f_dpcom[0]);
        wr(q+QC_TYPEC,dp->f_dpcom[4]);
        wr(q+QC_SWI,dp->f_dpcom[3]);
        wr(q+QC_SWRST,dp->f_dpcom[1]);
        wr(q+QC_PWRDN,dp->f_dpcom[2]);
        wr(q+QC_RSTOVRD,dp->f_dpcom[5]);
        hes_com_barrier();
        for(unsigned i=0;i<6;i++)
            if(rd(q+hes_com_regs[i])!=dp->f_dpcom[i])hes_fault=4;
    }
    dp->w_phy=false;
}
