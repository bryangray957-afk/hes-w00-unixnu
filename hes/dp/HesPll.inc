// SPDX-License-Identifier: BSD-2-Clause-Patent
// HES-W00 .117 msm_drm, DP PLL 3nm v1. The clock parent is the existing
// 19.2 MHz reference. Keep the original non-SSC, single-stream configuration.
// External display training owns only QSERDES DP, DP PHY and the DP TX pair.
// The USB PCS, USB TX/RX, DP_COM and power controller stay with their owners.
static bool hes_pll_accessible(void)
{
    uint32_t g,a,c;
    return !dp->jfull && hes_current_connector() &&
        qmp_on(&g,&a,&c) && mdss_on(&g,&a,&c);
}

static bool hes_pll_wait(vm_offset_t addr,uint32_t bit)
{
    for(unsigned i=0;i<=20;i++){
        if(!hes_pll_accessible())return false;
        const uint32_t v=rd(addr);
        if(v==~0u)return false;
        if(v&bit)return true;
        if(i!=20)delay(500);
    }
    return false;
}

// dp_catalog_ctrl_phy_lane_cfg_v420 and dp_config_vco_rate_3nm.
// Columns are the 1.62, 2.70 and 5.40 Gbit/s per-lane values. The divider
// latches twice, first before enabling the bias and once after TX setup.
static bool hes_pll_configure(unsigned ri,unsigned lanes)
{
    static const struct {uint16_t off;uint8_t val;} fixed[]={
        {0x17c,0x15},{0x110,0x3b},{0x0e4,2},{0x0e0,0x0c},{0x0e8,6},
        {0x164,0x30},{0x0f4,7},{0x078,0x36},{0x074,0x16},{0x070,6}
    },bias[]={
        {0x174,0x12},{0x0a0,0x3f},{0x0a4,0},{0x140,0},{0x0bc,0x0a},
        {0x07c,0x14},{0x13c,0},{0x0dc,0x17},{0x170,0x0f}
    },tx[]={
        {0x20,0x30},{0x2c,0x3b},{8,0x0f},{0x1c,3},{0xc0,0x0f},
        {0x60,0},{0xc4,0},{0x3c,0x0c},{0x40,0x0c},{0x24,4}
    };
    static const struct {uint16_t off;uint8_t value[3];} synth[]={
        {0x03c,{5,3,1}},{0x088,{0x34,0x34,0x46}},{0x090,{0,0,0}},
        {0x094,{0xc0,0xc0,0}},{0x098,{0x0b,0x0b,5}},{0x080,{0x37,7,0x0f}},
        {0x084,{4,7,0x0e}},{0x120,{4,8,8}}
    };
    if(ri>2 || (lanes!=1 && lanes!=2 && lanes!=4) || !hes_pll_accessible())return false;
    const vm_offset_t q=dp->qmp,s=q+QD_SERDES;
    const bool rev=dp->rev!=0;
    dp->s3_done|=S3_PHY;
    jw(q+QD_PHY+0xc8,(rev?0x20u:0x10u)|lanes);
    jw(q+QD_CFG1,15);
    jw(q+QD_PD_CTL,lanes==4?0x7d:rev?0x6d:0x75);
    hes_com_barrier();
    if(!hes_pll_accessible())return false;
    for(unsigned i=0;i<sizeof(fixed)/sizeof(fixed[0]);i++)jw(s+fixed[i].off,fixed[i].val);
    for(unsigned i=0;i<sizeof(synth)/sizeof(synth[0]);i++)jw(s+synth[i].off,synth[i].value[ri]);
    jw(q+QD_VCO_DIV,rate_vco[ri]);
    for(unsigned i=0;i<sizeof(bias)/sizeof(bias[0]);i++)jw(s+bias[i].off,bias[i].val);
    jw(s+0x058,ri==2?0x97:0x71);
    jw(s+0x05c,ri==2?0x10:0x0c);
    hes_com_barrier();
    if(!hes_pll_accessible())return false;
    jw(q+QD_MODE,rev?0x4c:0x5c);
    jw(q+QD_AUX_CFG0+4,0x13);
    jw(q+QD_AUX_CFG0+8,0xa4);
    for(unsigned k=0;k<2;k++){
        const vm_offset_t t=q+(k?QD_TXB:QD_TXA);
        jw(q+(k?QD_LANE23:QD_LANE01),5);
        for(unsigned i=0;i<sizeof(tx)/sizeof(tx[0]);i++)jw(t+tx[i].off,tx[i].val);
    }
    hes_com_barrier();
    if(!hes_pll_accessible())return false;
    const uint32_t div=rd(q+QD_VCO_DIV);
    if(div==~0u)return false;
    jw(q+QD_VCO_DIV,(div&~3u)|rate_vco[ri]);
    return !dp->jfull;
}

// dp_pll_prepare. Only enter the next state if the previous lock was
// observed. In particular don't start the TX drivers on a lost reference.
static bool s3_phy_on(uint32_t ri,uint32_t lanes)
{
    if(!hes_pll_configure(ri,lanes))return false;
    const vm_offset_t q=dp->qmp,s=q+QD_SERDES;
    jw(q+QD_CFG,1);
    jw(q+QD_CFG,5);
    jw(q+QD_CFG,1);
    jw(q+QD_CFG,9);
    jw(s+QS_RESETSM,0x20);
    hes_com_barrier();
    if(!hes_pll_wait(s+QS_C_READY,1) || !hes_pll_wait(s+QS_CMN,1) ||
       !hes_pll_wait(s+QS_CMN,2))return false;
    jw(q+QD_CFG,0x19);
    hes_com_barrier();
    return hes_pll_wait(q+QD_STATUS,1) && hes_pll_wait(q+QD_STATUS,2);
}

// .117 dp_ctrl_on starts link and interface clocks before late_phy_init.
static bool hes_pll_late(unsigned lanes)
{
    if(!hes_pll_accessible() || (rd(dp->cc+CC_LINK)&0x80000001u)!=1 ||
       (rd(dp->cc+CC_LINK_INTF)&0x80000001u)!=1)return false;
    const vm_offset_t q=dp->qmp,a=q+QD_TXA,b=q+QD_TXB;
    const bool rev=dp->rev!=0;
    const unsigned bias=lanes==1?0x3e:0x3f;
    jw(a+QT_HIGHZ,lanes==1 && rev?0x13:0x10);
    jw(a+QT_BIAS,lanes==4 || rev?bias:0x15);
    jw(b+QT_HIGHZ,lanes==1 && !rev?0x13:0x10);
    jw(b+QT_BIAS,lanes==4 || !rev?bias:0x15);
    jw(q+QD_CFG,0x18);
    delay(2000);
    if(!hes_pll_accessible())return false;
    jw(q+QD_CFG,0x19);
    hes_com_barrier();
    if(!hes_pll_wait(q+QD_STATUS,2))return false;
    jw(a+QT_POL,0x0a);jw(b+QT_POL,0x0a);
    jw(a+QT_DRV,0x27);jw(b+QT_DRV,0x27);
    jw(a+QT_EMP,0x20);jw(b+QT_EMP,0x20);
    return !dp->jfull;
}

// dp_catalog_ctrl_update_vx_px_v420 applies the initial pair on both
// drivers before the requested pair from this board's DT swing tables.
static bool s3_swing(uint32_t ri,uint32_t v,uint32_t p)
{
    if(ri>2 || v>3 || p>3 || v+p>3 || !hes_pll_accessible())return false;
    const uint8_t a=sw_tab[ri==2][v][p],b=pe_tab[ri==2][v][p];
    if(a==0xff || b==0xff)return false;
    for(unsigned pass=0;pass<2;pass++){
        for(unsigned i=0;i<2;i++){
            const vm_offset_t t=dp->qmp+(i?QD_TXB:QD_TXA);
            jw(t+QT_DRV,pass?(a|0x20u):0x2a);
            jw(t+QT_EMP,pass?(b|0x20u):0x20);
        }
    }
    return !dp->jfull;
}
