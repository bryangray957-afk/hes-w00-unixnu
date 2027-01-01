// SPDX-License-Identifier: BSD-2-Clause-Patent
// DPTX0/SST. Called only while the link mutex is held. The audio worker
// never enters the display locks and receives no EDID or hardware pointer.
extern void hes_dpa_offer(uint32_t);
extern bool hes_dpa_wanted(uint32_t);
extern void hes_dpa_engine(uint32_t);
extern bool hes_dpa_busy(void);
extern void hes_dpa_report(void);
// Keep the connector generation across a mode-only retrain. A full
// detach or downstream topology change must revoke old CoreAudio users
// even when the two notifications arrive in one dispatch callback.
static uint32_t snd_serial=1u<<16,snd_ticket;
static void snd_new_sink(void)
{
    snd_serial=(snd_serial & 0xffff0000u)+0x10000u;
    if(!snd_serial)snd_serial=0x10000u;
}
static struct { vm_offset_t reg; uint32_t saved; } snd_old[LA_WORDS];
static unsigned snd_count;
static bool snd_error;

static bool snd_capable(const uint8_t *e,unsigned blocks)
{
    if(!e || blocks<2 || blocks>4 || e[126]!=blocks-1)return false;
    for(unsigned i=1;i<blocks;i++){
        const uint8_t *p=e+128*i;
        if(p[0]!=2 || p[1]<2 || p[2]>127 || (p[2] && p[2]<4))continue;
        uint8_t check=0;
        for(unsigned j=0;j<128;j++)check+=p[j];
        if(check)continue;
        // CTA Basic Audio includes two channels, 48 kHz, signed 16-bit PCM.
        bool ok=(p[3]&0x40)!=0;
        for(unsigned j=4;j<p[2];){
            const unsigned h=p[j++],n=h&31;
            if(j+n>p[2]){ok=false;break;}
            if((h>>5)==1){
                if(n%3){ok=false;break;}
                for(unsigned q=j;q<j+n;q+=3)
                    if((p[q]>>3)==1 && (p[q]&7) && (p[q+1]&4) && (p[q+2]&1))ok=true;
            }
            j+=n;
        }
        if(ok)return true;
    }
    return false;
}

// A separate, bounded undo log leaves all link-training writes intact and
// does not grow across successive playback starts on one physical cable.
static void snd_write(vm_offset_t a,uint32_t v)
{
    if(snd_error)return;
    if(snd_count>=LA_WORDS){snd_error=true;return;}
    snd_old[snd_count].reg=a;
    snd_old[snd_count++].saved=rd(a);
    wr(a,v);
    if(rd(a)!=v)snd_error=true;
}
static void snd_quiet(void)
{
    hes_dpa_engine(0);
    if(snd_count && dpa_link_on()){
        while(snd_count){
            --snd_count;
            wr(snd_old[snd_count].reg,snd_old[snd_count].saved);
            (void)rd(snd_old[snd_count].reg);
        }
    }
    snd_count=0;
    dp->dpa_on=false;
}
static void snd_remove(void)
{
    if(!snd_ticket && !snd_count)return;
    snd_ticket=0;
    hes_dpa_offer(0);
    // Let the DSP drain once before stopping the transport. A dead DSP
    // cannot hold up HPD or the USB role switch indefinitely.
    for(unsigned i=0;i<40 && hes_dpa_busy();i++)IOSleep(2);
    snd_quiet();
}
static void snd_stream(bool ready)
{
    if(!ready){snd_remove();return;}
    if(snd_ticket || !dp->lk.up || !hes_current_connector() ||
       !snd_capable(dp->edid,dp->eblocks) || !dpa_link_on() ||
       dp->s3_ri>2 || (dp->s3_ln!=1 && dp->s3_ln!=2 && dp->s3_ln!=4) ||
       (rd(dp->dpl+LA_CFG)&1u))return;
    if(!(++snd_serial&0xffffu))snd_new_sink();
    snd_ticket=snd_serial;
    hes_dpa_offer(snd_ticket);
}
static void snd_service(void)
{
    if(!snd_ticket)return;
    if(!dp->dpu_on || !dp->lk.up || !hes_current_connector() ||
       !(dp->s3_done&S3_STREAM) || !dpa_link_on() || !(rd(dp->dpl+L_READY)&1u)){
        snd_remove();return;
    }
    if(!hes_dpa_wanted(snd_ticket)){
        if(dp->dpa_on && !hes_dpa_busy())snd_quiet();
        return;
    }
    if(dp->dpa_on)return;
    snd_error=false;
    if(rd(dp->dpl+LA_CFG)&1u){snd_remove();return;}
    // Two-channel SDP headers including parity and RBR/HBR/HBR2 ACR,
    // adapted from the pinned Iceland driver. Enable the engine last.
@SOUND_REGS@
    snd_write(l+LA_CFG,rd(l+LA_CFG)|1u);
    if(snd_error || !hes_current_connector() || !hes_dpa_wanted(snd_ticket)){
        if(snd_error)snd_remove();else snd_quiet();
        return;
    }
    dp->dpa_on=true;
    hes_dpa_engine(snd_ticket);
}
