// SPDX-License-Identifier: BSD-2-Clause-Patent
// Included after the generated production worker. Only the Apple APIs,
// the two MMIO primitives, and the sink behind AUX are simulated.
static struct {
    uint32_t reg[0xa000/4],tx[0x3000/4],phy[0x4000/4];
    uint8_t dpcd[0x700],edid[512],fifo[20],reply[16];
    unsigned n,pos,seg,off,mode,handle,acks,signals,aux,transactions;
    bool bad_read,fail_cr,miss_video,stuck,busy,pll_down,drop_hbr2,oscillate;
    unsigned remove_at,nack,adjusts,pin,pincfg,shared,common_writes;
    unsigned com_off[8],com_value[8],aux_error,clear_count,clear_values[3];
    bool unstable;
} sim;
static bool joined,trace_pll;
static uint32_t offer,playing,engine;
void hes_dpa_report(void){}
static bool lose_sdp,draining;
void hes_dpa_offer(uint32_t seq){offer=seq;}
bool hes_dpa_wanted(uint32_t seq){return seq && seq==playing;}
void hes_dpa_engine(uint32_t seq){engine=seq;}
bool hes_dpa_busy(void){return draining;}
extern bool sim_ready(void),sim_busy(void);
extern void sim_begin(void),sim_signal(void),sim_process(void),sim_end(void),sim_frames(unsigned,unsigned);
extern void sim_wedge(void),sim_quarantined(void);
static unsigned map_calls,map_fail;
vm_offset_t ml_io_map_unmappable(vm_offset_t pa,vm_size_t bytes,unsigned attr){
    ++map_calls;
    if(map_fail && pa==(QMP_PA&~(vm_offset_t)0x3fff)){--map_fail;return 0;}
    assert(!(pa%16384) && !(bytes%16384) && attr==VM_WIMG_IO);
    return pa;
}
uint32_t iceland_dpout_max_width(void){return 3840;}
unsigned hes_dp_state(unsigned h){return h==sim.handle?sim.mode:0;}
static unsigned fail_head,head_calls;
bool hes_external_start(void){
    ++head_calls;
    if(fail_head){--fail_head;return false;}
    return true;
}
bool hes_dp_scanout_ready(void){return !joined || sim_ready();}
bool hes_dp_scanout_busy(void){return joined?sim_busy():sim.busy;}
void hes_dp_scanout_signal(void){++sim.signals;if(joined)sim_signal();}
int hes_dp_aux_switch(bool enable,bool rev){
    assert(enable!=sim.aux);
    if(enable)assert(rev==(sim.shared?(bool)(sim.pin&1):(bool)(sim.mode&256)));
    sim.aux=enable;
    return 0;
}
void hes_record(const char *s){
    assert(!strncmp(s,"MARK DAILY DP",13));
    ++sim.acks;
}
void IOSleep(unsigned ms){
    usec+=ms*1000;
    if(joined && !lock){sim_process();return;}
    if(dp && !lock && !sim.stuck && !dp->lk.up && dp->dpu_on){
        iceland_dp_stream(false);
        sim.busy=false;
    }
}
static uint32_t *word(uintptr_t a){
    assert(!(a%4));
    if(a>=DISPCC && a<DISPCC+sizeof(sim.reg))return sim.reg+(a-DISPCC)/4;
    if(a>=QMP_PA && a<QMP_PA+sizeof(sim.phy))return sim.phy+(a-QMP_PA)/4;
    if(a>=DP_AHB_PA && a<DP_AHB_PA+sizeof(sim.tx))return sim.tx+(a-DP_AHB_PA)/4;
    fprintf(stderr,"unexpected DP register 0x%lx\n",(unsigned long)a);
    abort();
}
static void transmit(bool i2c){
    assert(sim.aux && sim.n>=4);
    ++sim.transactions;
    uint8_t *p=sim.fifo;
    bool read=(p[0]&0x10)!=0;
    unsigned address=((unsigned)(p[0]&15)<<16)|(p[1]<<8)|p[2],n=p[3]+1;
    assert(n<=16 && sim.n==4+(read?0:n));
    if(sim.remove_at==sim.transactions){sim.mode=0;return;}
    if(sim.aux_error==sim.transactions || *word(QMP_PA+QD_AUX_INT6)){
        *word(QMP_PA+QD_AUX_INT6)=1;
        *word(DP_AHB_PA+A_INTR)|=I_AUXERR;
        return;
    }
    uint32_t result=I_DONE;
    if(!i2c){
        assert(address+n<=sizeof sim.dpcd);
        if(read) {
            memcpy(sim.reply,sim.dpcd+address,n);
            if(address==0x202 && (sim.fail_cr || sim.oscillate || (sim.drop_hbr2 && sim.dpcd[0x100]==20))){
                memset(sim.reply,0,n);
                if(sim.oscillate)sim.reply[4]=sim.reply[5]=((++sim.adjusts)&1)?0x11:0x22;
            }
            if(address<=0x204 && address+n>0x204)sim.dpcd[0x204]&=~0x40;
        }else {
            assert((address>=0x100 && address+n<=0x110) || (address==0x600 && n==1));
            if(sim.nack==address)result=1u<<6;
            else memcpy(sim.dpcd+address,p+4,n);
        }
    }else if(!read){
        assert(n==1 && (address==0x30 || address==0x50));
        if(address==0x30)sim.seg=p[4];else sim.off=p[4];
    }else{
        assert(address==0x50 && n==16 && sim.seg<=1 && sim.off<=240);
        memcpy(sim.reply,sim.edid+sim.seg*256+sim.off,16);
        sim.seg=0; // I2C STOP
        if(sim.bad_read)result=1u<<18;
    }
    *word(DP_AHB_PA+A_INTR)|=result;
}
static uint32_t rd(vm_offset_t a){
    ++dp->loads;
    if(a==dp->gcc27 || a==dp->gusb+0x68 || a==dp->gusb+0x6c)return 1;
    if(a==dp->cc+CC_GDSC || a==dp->g50+0x18)return 1u<<31;
    if(a==dp->t60)return sim.pincfg;
    if(a==dp->t60+4)return sim.unstable?sim.pin++:sim.pin;
    if(a==dp->qmp+QD_SERDES+QS_C_READY || a==dp->qmp+QD_SERDES+QS_CMN ||
       a==dp->qmp+QD_STATUS)return sim.pll_down?0:3;
    if(a==dp->dp+X_AUX_DATA){
        unsigned i=sim.pos++;
        assert(i<=16);
        return !i?0:((i-1)<<16)|((uint32_t)sim.reply[i-1]<<8);
    }
    return *word(a);
}
static void wr(vm_offset_t a,uint32_t v){
    if(trace_pll && a>=dp->qmp && a<dp->qmp+0x4000)
        printf("%x %x\n",(unsigned)(a-dp->qmp),v);
    if(a>=dp->qmp && a<dp->qmp+32){
        assert(!sim.shared);
        if(sim.common_writes<8){
            sim.com_off[sim.common_writes]=(unsigned)(a-dp->qmp);
            sim.com_value[sim.common_writes]=v;
        }
        ++sim.common_writes;
    }
    if(a==dp->qmp+QD_AUX_INTCLR){
        assert(sim.clear_count<3 && *word(QMP_PA+QD_AUX_INT6));
        sim.clear_values[sim.clear_count++]=v;
        if(sim.clear_count==3 && !v)*word(QMP_PA+QD_AUX_INT6)=0;
    }
    uint32_t *w=word(a);
    if(lose_sdp && a==dp->dpl+LA_ST0){lose_sdp=false;return;}
    if(a==dp->dp+X_AUX_DATA){
        if(v&1){sim.pos=0;return;}
        if(v>>31)sim.n=0;
        assert(sim.n<sizeof(sim.fifo));
        sim.fifo[sim.n++]=(v>>8)&255;
    }
    if(a==dp->dp+X_AUX_TRANS && (v&0x200))transmit((v&0x100)!=0);
    if(a==dp->dp+A_INTR || a==dp->dp+A_INTR2){
        *w&=~(v>>1);
        return;
    }
    if(a==dp->dpl+L_STATE){
        *word(dp->dpl+L_READY)=(v&15)<<3;
        if(v==0x80 && !sim.miss_video){
            *word(dp->dp+A_INTR2)|=1;
            *word(dp->dpl+L_READY)|=1;
        }
        if(v==0x100)*word(dp->dp+A_INTR2)|=8;
    }
    if(a==dp->cc+CC_AUX_RCG || a==dp->cc+CC_LINK_RCG || a==dp->cc+CC_PIXEL0_RCG)v&=~1u;
    *w=v;
}
static void checksum(uint8_t *p){
    uint8_t sum=0;
    for(unsigned i=0;i<127;i++)sum+=p[i];
    p[127]=(uint8_t)-sum;
}
static void reset(bool two,bool rev){
    assert(!lock && !sim.aux);
    memset(&sim,0,sizeof sim);
    sim.handle=0x131;
    sim.mode=0xa00|(two?0xc4:0x83)|(rev?256:0);
    sim.pin=rev;
    sim.shared=two;
    sim.phy[QC_MODE/4]=two?3:0;
    sim.phy[QC_PWRDN/4]=two;
    sim.phy[QC_TYPEC/4]=2u|rev;
    uint8_t *d=sim.dpcd,*e=sim.edid;
    d[0]=0x14;d[1]=0x14;d[2]=0xc4;
    d[0x200]=1;d[0x202]=d[0x203]=0x77;d[0x204]=1;
    memset(e+1,255,6);e[8]=0x0f;e[10]=0x91;e[18]=1;e[19]=4;e[20]=128;e[126]=1;
    checksum(e);
    e+=128;
    e[0]=2;e[1]=3;e[2]=9;e[4]=0x44;e[5]=16;e[6]=95;e[7]=97;e[8]=4;
    checksum(e);
}
static bool step(void){return hes_dp_link_update(sim.handle,sim.mode,(sim.mode&0xc0)==0xc0);}
static void test_early_display_failure(void){
    assert(!dp);
    reset(false,true);
    fail_head=2;
    assert(step() && !dp && !map_calls && head_calls==1);
    for(unsigned i=0;i<10;i++)assert(step() && head_calls==1 && !sim.transactions);
    IOSleep(250);
    assert(step() && !dp && !map_calls && head_calls==2);
    IOSleep(499);assert(step() && head_calls==2);
    IOSleep(1);
    map_fail=3;
    for(unsigned i=0;i<3;i++){
        assert(step() && !dp && !hes_fault);
        assert(!sim.aux && !sim.common_writes && !sim.transactions);
        const unsigned calls=map_calls;
        for(unsigned j=0;j<4;j++)assert(step() && !dp && map_calls==calls);
        IOSleep(1000);
    }
    assert(!map_fail && map_calls==9 && step() && !dp && map_calls==9);
    sim.mode=0;
    assert(hes_dp_link_end() && !hes_fault);
    reset(false,false);++sim.handle;
    assert(step() && dp && dp->lk.up && map_calls==10);
    // Exercise the actual generated RCG divider without truncating the
    // fractional 0.5 kHz common to the wide NTSC modes.
    for(unsigned k=0;k<2;k++){
        unsigned pixel=k?296703u:593407u,m=0,n=0;
        frac16(pixel,2u*rate_px[2],&m,&n);
        assert(m && n && m<=65535 && n<=65535);
        assert(s3_pclk_on(2,pixel,true) && dp->pm==m && dp->pn==n);
        uint64_t a=(uint64_t)m*2u*rate_px[2],b=(uint64_t)pixel*n;
        assert((a>b?a-b:b-a)*1000000ull<=b);
    }
    sim.mode=0;
    assert(hes_dp_link_end() && !sim.aux);
    puts("HES DP startup failed before PHY, original USB lease usable and missing window restored on next attach OK");
}
static void check_link(unsigned w,unsigned h,unsigned mhz,unsigned lanes){
    struct iceland_dp_link view;
    assert(iceland_dp_get_link(&view) && view.up && view.hpd && view.chosen<view.n_modes);
    struct iceland_dp_mode *m=&view.modes[view.chosen];
    assert(view.lanes==lanes && w==m->hdisplay && h==m->vdisplay && mhz==m->vrefresh_mhz);
    assert(view.wide_bus==hes_dp_wide(w,m->pclk_khz));
    assert(!*word(dp->dpp0+P_TPG) && !*word(dp->dpp0+P_BIST) && !*word(dp->dpp0+P_TE));
}
static unsigned mode_index(unsigned w,unsigned h,unsigned mhz){
    for(unsigned i=0;i<dp->lk.n_modes;i++){
        const struct iceland_dp_mode *m=&dp->lk.modes[i];
        if(m->hdisplay==w && m->vdisplay==h && m->vrefresh_mhz==mhz)return i;
    }
    return ~0u;
}
static void disconnect(void){
    uint32_t usb=sim.shared?3:0;
    sim.mode=0;
    assert(hes_dp_link_end());
    assert(!lock && !sim.aux && !sim.busy && !iceland_dp_lit() && !dp->lk.up &&
           !dp->up && !dp->done && !dp->s3_done && !dp->ml.count &&
           sim.phy[0]==usb && !sim.reg[CC_AUX/4] && !sim.reg[CC_LINK/4] &&
           !sim.reg[CC_PIXEL0/4] && !sim.reg[CC_LINK_INTF/4]);
    assert(iceland_dp_set_mode(0)==-EBUSY);
}
static void test_cables(void){
    // Exact dedicated-mode handoff from .117 USB suspend. Retain power
    // on the common bank. Restore all six words even on failed training.
    for(unsigned i=0;i<4;i++){
        reset(false,i&1);
        sim.phy[QC_MODE/4]=1;
        sim.phy[QC_PWRDN/4]=1;
        sim.phy[QC_TYPEC/4]^=1;
        unsigned saved[6];
        for(unsigned j=0;j<6;j++)saved[j]=sim.phy[hes_com_regs[j]/4];
        sim.pll_down=(i&2)!=0;
        bool ok=step();
        if(sim.pll_down)assert(!dp->lk.up);
        else assert(ok && dp->lk.up && sim.phy[QC_MODE/4]==2);
        sim.mode=0;
        assert(hes_dp_link_end() && !lock && !sim.aux && !dp->lk.up);
        for(unsigned j=0;j<6;j++)assert(saved[j]==sim.phy[hes_com_regs[j]/4]);
    }
    for(unsigned i=0;i<16;i++){
        const bool two=i&1,rev=i&2;
        reset(two,rev);
        if(i&8)sim.mode^=0x100; // dedicated DP trusts PAN, shared DP preserves live PIPE
        if(i&4)sim.mode+=2;
        assert(step());
        check_link(two?1920:3840,two?1080:2160,60000,two?2:4);
        assert(sim.phy[0]==(two?3:2));
        const unsigned side=two?rev:((sim.mode>>8)&1u);
        assert((sim.phy[4]&1)==side);
        assert(sim.common_writes==(two?0u:8u));
        if(!two){
            const unsigned off[]={0x1c,0,4,0x10,0xc,4,8,0x1c};
            const unsigned val[]={10,2,1,2|side,0,0,1,0};
            for(unsigned j=0;j<8;j++)
                assert(sim.com_off[j]==off[j] && sim.com_value[j]==val[j]);
        }
        assert(sim.signals==1 && dp->lk.n_modes==(two?3:4));
        assert(iceland_dp_set_mode(dp->lk.n_modes)==-EINVAL);
        assert(iceland_dp_set_mode(~0u)==-EINVAL);
        iceland_dp_stream(true);
        assert(iceland_dp_lit());
        sim.busy=true;
        assert(0==iceland_dp_set_mode(mode_index(1280,720,60000)));
        assert(step());
        assert(sim.signals==3 && !sim.busy && !iceland_dp_lit());
        check_link(1280,720,60000,two?2:4);
        // A stale request in the old connector generation cannot change this one.
        __atomic_store_n(&dp->req,((uint64_t)(dp->lk.seq-2)<<32)|0u,__ATOMIC_RELEASE);
        assert(step() && sim.signals==3);
        check_link(1280,720,60000,two?2:4);
        assert(0==iceland_dp_set_mode(mode_index(3840,2160,30000)));
        assert(step());
        check_link(3840,2160,30000,two?2:4);
        iceland_dp_stream(true);
        sim.busy=true;
        assert(iceland_dp_lit());
        unsigned seq=dp->lk.seq;
        sim.mode+=0x800;
        sim.mode|=0x400;
        assert(step() && dp->lk.seq==seq);
        sim.dpcd[0x204]|=0x40;
        sim.mode+=0x800;
        assert(step() && !dp->lk.up && !sim.busy && !sim.aux);
        IOSleep(160);
        assert(step());
        check_link(two?1920:3840,two?1080:2160,60000,two?2:4);
        sim.mode&=~0x200u;
        assert(step() && !dp->lk.up && !sim.aux && sim.phy[0]==(two?3u:0u));
        sim.mode|=0x200u;
        assert(step());
        check_link(two?1920:3840,two?1080:2160,60000,two?2:4);
        disconnect();
    }
}
static void test_shared_ownership(void){
    for(unsigned i=0;i<8;++i){
        reset(i!=7,false);
        switch(i){
        case 0:sim.pincfg=0x200;break;
        case 1:sim.unstable=true;break;
        case 2:sim.phy[QC_TYPEC/4]^=1;break;
        case 3:sim.phy[QC_MODE/4]=1;break;
        case 4:sim.phy[QC_PWRDN/4]=0;break;
        case 5:sim.phy[QC_SWRST/4]=1;break;
        case 6:sim.phy[QC_RSTOVRD/4]=4;break;
        case 7:sim.phy[QC_MODE/4]=3;break;
        }
        const unsigned initial=sim.phy[QC_MODE/4];
        assert(step() && !dp->lk.up && !sim.aux && !sim.transactions);
        sim.mode=0;
        assert(hes_dp_link_end() && !sim.common_writes && sim.phy[QC_MODE/4]==initial);
    }
}
static void test_limits(void){
    reset(false,false);
    sim.dpcd[5]=0x11;sim.dpcd[0x80]=3;sim.dpcd[0x81]=120;
    assert(step());
    check_link(1920,1080,60000,4);
    assert(dp->ml.tmds_max_khz==300000 && mode_index(3840,2160,60000)==~0u);
    disconnect();
    reset(false,false);
    sim.dpcd[1]=0x0a;
    assert(step() && !dp->ml.tmds_max_khz);
    check_link(1920,1080,60000,4);
    disconnect();
    reset(false,false);
    sim.drop_hbr2=true;
    assert(step());
    check_link(1920,1080,60000,4);
    assert(dp->s3_ri==1);
    disconnect();
    reset(true,true);
    sim.dpcd[2]=1;
    assert(step());
    check_link(1920,1080,60000,1);
    assert(!(sim.dpcd[0x101]&0x80));
    disconnect();
}
static void le16put(uint8_t *p,unsigned v){p[0]=v; p[1]=v>>8;}
static void displayid(uint8_t *edid, bool type7, unsigned extra){
    unsigned step=20+extra;
    memset(edid,0,128);
    edid[0]=0x70;edid[1]=type7?0x20:0x13;edid[2]=step+3;
    edid[5]=type7?0x22:3;edid[6]=extra<<4;edid[7]=step;
    uint8_t *d=edid+8;
    unsigned khz=(type7?241500u:24150u)-1;
    le16put(d,khz);d[2]=khz>>16;
    le16put(d+4,2559);le16put(d+6,159);le16put(d+8,0x802f);le16put(d+10,31);
    le16put(d+12,1439);le16put(d+14,40);le16put(d+16,2);le16put(d+18,4);
    unsigned sum=0;
    for(unsigned n=1;n<step+8;n++)sum+=edid[n];
    edid[step+8]=-sum;checksum(edid);
}
static void test_descriptors(void){
    for(unsigned i=0;i<9;i++){
        reset(false,false);
        displayid(sim.edid+128,i!=0,i?i-1:0);
        assert(step());
        check_link(2560,1440,241500000000ull/(2720u*1481),4);
        assert(dp->lk.modes[dp->lk.chosen].vsync_neg==1);
        assert(dp->lk.modes[dp->lk.chosen].hsync_neg==0);
        disconnect();
    }
    reset(false,false);
    sim.edid[126]=3;checksum(sim.edid);
    sim.edid[127+128]++; // corrupted first extension
    displayid(sim.edid+256,true,0);
    memcpy(sim.edid+384,sim.edid+128,128);
    sim.edid[384+7]=107; // UHD 60, aspect-ratio alias
    checksum(sim.edid+384);
    assert(step());
    assert(dp->eblocks==3 && dp->lk.edid_len==256 && dp->lk.edid[126]==1);
    uint8_t e[512];
    const unsigned old=dp->lk.seq;
    assert(!hes_dp_copy_edid(old,e,383));
    assert(hes_dp_copy_edid(old,e,sizeof e)==384 && e[126]==2 && e[128]==0x70 && e[256]==2);
    for(unsigned i=0;i<4;i++){
        unsigned sum=0;
        for(unsigned j=0;j<128;j++)sum+=i==3?dp->lk.edid[j]:e[128*i+j];
        assert(!(sum&255));
    }
    check_link(3840,2160,60000,4);
    const unsigned qhd=mode_index(2560,1440,241500000000ull/(2720u*1481));
    assert(qhd!=~0u && !hes_dp_select_mode(qhd,old));
    assert(step());
    assert(hes_dp_select_mode(qhd,old)==-EBUSY && !hes_dp_copy_edid(old,e,sizeof e));
    check_link(2560,1440,241500000000ull/(2720u*1481),4);
    disconnect();
    // Reject invalid lengths, inner DisplayID checksum, Y420-only VDBs,
    // interlaced timings, extended VICs that alias a low 7-bit number.
    for(unsigned i=0;i<7;i++){
        reset(true,false);
        uint8_t *p=sim.edid+128;
        if(i<3){
            displayid(p,true,0);
            if(!i)p[28]^=1;
            if(i==1)p[2]=124;
            if(i==2){p[11]|=16;p[28]-=16;}
        }else if(i==3){p[2]=7;p[4]=0xe2;p[5]=14;p[6]=16;}
        else if(i==4){p[2]=6;p[4]=0x41;p[5]=197;}
        else if(i==5)p[2]=128;
        else p[4]=0x5f;
        checksum(p);
        assert(step() && !dp->lk.up);
        disconnect();
    }
}
static void test_changes(void){
    reset(true,true);
    sim.dpcd[5]=1;sim.dpcd[0x200]=0;
    for(unsigned i=0;i<3;i++){
        assert(step() && !sim.aux && !dp->lk.up);
        IOSleep(1000);
    }
    unsigned n=sim.transactions;
    assert(step() && n==sim.transactions);
    sim.dpcd[0x200]=1;sim.mode+=0x800;sim.mode|=0x400;
    assert(step());check_link(1920,1080,60000,2);
    assert(hes_trace.phase==PH_UP && hes_trace.ln==2);
    assert(hes_dp_link_stage(sim.handle)==PH_UP && !hes_dp_link_stage(sim.handle+8));
    sim.dpcd[0x200]=0;
    IOSleep(3200);
    assert(step() && !dp->lk.up);
    sim.dpcd[0x200]=1;
    IOSleep(160);
    assert(step());check_link(1920,1080,60000,2);
    hes_dp_latch_failed();
    assert(step() && !dp->lk.up);
    IOSleep(310);
    assert(step());check_link(1920,1080,60000,2);
    hes_dp_latch_failed();
    assert(step() && !dp->lk.up);
    IOSleep(3000);
    assert(step() && !dp->lk.up);
    disconnect();
    const unsigned logs=sim.acks;
    assert(hes_trace.phase==PH_SCAN && !hes_dp_link_stage(sim.handle));
    hes_dp_link_history();hes_dp_link_history();
    assert(sim.acks==logs+1);
}
static void test_aux_clear(bool trace){
    for(unsigned shared=0;shared<2;shared++){
        reset(shared,true);
        sim.aux_error=2;
        assert(step() && dp->lk.up && sim.clear_count==3);
        assert(sim.clear_values[0]==31 && sim.clear_values[1]==159 && !sim.clear_values[2]);
        if(trace)for(unsigned i=0;i<3;i++)printf("%u %u %u\n",shared,QD_AUX_INTCLR-QD_PHY,sim.clear_values[i]);
        disconnect();
    }
}
static void test_faults(void){
    test_aux_clear(false);
    for(unsigned trial=0;trial<15;trial++){
        reset(false,true);
        switch(trial){
        case 0:sim.edid[127]++;break;
        case 1:sim.edid[255]++;break;
        case 2:sim.fail_cr=true;break;
        case 3:sim.bad_read=true;break;
        case 4:sim.oscillate=true;break;
        case 5:sim.pll_down=true;break;
        case 6:sim.dpcd[2]=0xff;break;
        case 7:sim.dpcd[1]=0;break;
        case 8:sim.nack=0x100;break;
        case 9:sim.nack=0x101;break;
        case 10:sim.nack=0x102;break;
        case 11:sim.nack=0x107;break;
        case 12:sim.nack=0x600;break;
        case 13:sim.nack=0x103;break;
        case 14:sim.dpcd[13]=1;sim.nack=0x10a;break;
        }
        assert(step() && !dp->lk.up && !sim.aux);
        disconnect();
    }
    reset(false,false);
    sim.miss_video=true;
    assert(step() && dp->lk.up);
    *word(dp->dp+A_INTR2)=1; // stale completion
    iceland_dp_stream(true);
    assert(!iceland_dp_lit());
    disconnect();
    reset(false,false);
    assert(step());
    const unsigned last=sim.transactions;
    disconnect();
    for(unsigned i=1;i<=last;i++){
        reset(false,false);
        sim.remove_at=i;
        assert(step());
        assert(!sim.mode && !dp->lk.up);
        disconnect();
    }
    printf("HES DP AUX removal at %u transfers, NACK, unstable levels, late IRQ and PLL failure OK\n",last);
}
static void test_joined(void){
    joined=true;
    sim_begin();
    for(unsigned i=0;i<4;i++){
        reset(i&1,i&2);
        assert(step());
        sim_frames(i&1?1920:3840,i&1?1080:2160);
        assert(!iceland_dp_set_mode(mode_index(1280,720,60000)));
        assert(step());
        sim_frames(1280,720);
        sim.mode=0;
        assert(hes_dp_link_end());
        sim_end();
    }
    reset(true,true);
    sim.miss_video=true;
    assert(step() && dp->lk.up);
    sim_process();
    assert(!iceland_dp_lit() && !sim_busy());
    assert(step() && !dp->lk.up && !sim.aux);
    sim.miss_video=false;
    IOSleep(310);assert(step());
    sim_frames(1920,1080);
    sim_wedge();
    sim.mode=0;
    assert(!hes_dp_link_end() && hes_fault==1 && sim.aux);
    sim_quarantined();
    puts("HES production link + scanout, 4 cable configurations, 36 BGRA/FP16 flips, video timeout and stalled DMA quarantine OK");
}
static void test_sound(void){
    for(unsigned kind=0;kind<10;++kind){
        reset(kind&1,kind&2);
        uint8_t *p=sim.edid+128;
        p[2]=13;p[9]=0x23;p[10]=0x09;p[11]=4;p[12]=1;
        switch(kind){
        case 0:p[3]=0x40;p[2]=9;break;
        case 1:break;
        case 2:p[10]=0x11;break; // compressed only
        case 3:p[10]=8;break;    // mono
        case 4:p[11]=2;break;    // no 48k
        case 5:p[12]=4;break;    // no 16-bit
        case 6:p[2]=12;break;    // short descriptor
        case 7:p[3]=0x40;break;  // bad checksum
        }
        checksum(p);
        if(kind==7){
            ++p[127];
            assert(!snd_capable(sim.edid,2));
            assert(step() && !dp->lk.up && !offer);
            disconnect();continue;
        }
        assert(step());
        iceland_dp_stream(true);
        assert(iceland_dp_lit());
        vm_offset_t l=dp->dpl;
        assert(!engine && !snd_count && !rd(l+LA_CFG));
        if(kind>=2 && kind<=7){assert(!offer);disconnect();continue;}
        assert(offer && offer!=playing);
        const unsigned before=dp->nj;
        const uint32_t level=rd(l+LA_LEVELS);
        const uint32_t cfg=rd(l+LA_SDP);
        assert(step() && !engine && !snd_count);
        playing=offer;
        if(kind==8){
            lose_sdp=true;
            assert(step() && !engine && !offer && !snd_count && !rd(l+LA_CFG));
            assert(rd(l+LA_LEVELS)==level && rd(l+LA_SDP)==cfg);
            assert(iceland_dp_lit());disconnect();continue;
        }
        for(unsigned i=0;i<24;++i){
            assert(step() && engine==offer && snd_count<=LA_WORDS && (rd(l+LA_CFG)&1));
            assert(rd(l+LA_ACR)==(0x80004100u|(dp->s3_ri<<4)));
            assert((rd(l+LA_LEVELS)&31)==((kind&1)?8:5));
            assert(dp->nj==before);
            playing=0;draining=true;
            assert(step() && engine);
            draining=false;assert(step() && !engine && !snd_count && !rd(l+LA_CFG));
            assert(rd(l+LA_LEVELS)==level && rd(l+LA_SDP)==cfg);
            playing=offer;
        }
        assert(step() && engine);
        if(kind==9)draining=true;
        uint32_t old_sink=offer>>16;
        disconnect();
        assert(old_sink && old_sink!=(snd_serial>>16));
        assert(!offer && !engine && !snd_count && !rd(l+LA_CFG));
        draining=false;
    }
    puts("HES DP LPCM capability, on-demand ACR, 72 play/drain cycles, bad SDP and disconnect OK");
}
static int trace_transmitter(void){
    assert(hes_link_init());
    for(unsigned r=0;r<3;r++)for(unsigned lanes=1;lanes<=4;lanes*=2)
        for(unsigned side=0;side<2;side++){
            reset(lanes!=4,side);
            hes_port=sim.handle;hes_mode=sim.mode;
            dp->rev=side;dp->nj=0;dp->s3_done=0;
            printf("PLL %u %u %u\n",r,lanes,side);
            trace_pll=true;
            assert(s3_phy_on(r,lanes));
            assert(!hes_pll_late(lanes)); // no TX before link clocks
            assert(s3_lclk_on() && hes_pll_late(lanes));
            trace_pll=false;
            s3_lclk_off();
        }
    for(unsigned r=0;r<3;r++)for(unsigned v=0;v<4;v++)for(unsigned p=0;p<4;p++){
        dp->nj=0;
        printf("TX %u %u %u\n",r,v,p);
        trace_pll=true;
        assert(s3_swing(r,v,p)==(v+p<=3));
        trace_pll=false;
    }
    return 0;
}
int main(int argc,char **argv){
    if(argc==2 && !strcmp(argv[1],"--aux")){test_aux_clear(true);return 0;}
    if(argc==2 && !strcmp(argv[1],"--pll"))return trace_transmitter();
    assert(argc==1);
    test_early_display_failure();
    test_sound();
    test_cables();
    test_shared_ownership();
    test_limits();
    test_descriptors();
    test_changes();
    test_faults();
    test_joined();
    puts("HES DP C/D/E/F normal/reversed, 2160p60/30, 1080p60, HPD and TMDS limit OK");
    return 0;
}
