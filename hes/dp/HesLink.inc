// SPDX-License-Identifier: BSD-2-Clause-Patent
// Only the role worker mutates the AUX/link state. It never holds the
// shared UFS lock, the battery receive thread, or an I2C session here.
// Saved in the role worker. The computer and monitor share one socket.
// Re-emit the last meaningful state only after USB returns to device mode.
void hes_dp_link_history(void)
{
    if(!hes_trace.phase)return;
    hes_dpa_report();
    char line[144];
    snprintf(line,sizeof(line),"MARK DAILY DPTRACE %u %u %u %u %u %u %u %u %u",
        hes_trace.phase,hes_trace.attempts,hes_trace.mode,hes_trace.aux,hes_trace.bad,
        hes_trace.blocks,hes_trace.tmds,hes_trace.ln,hes_trace.rate);
    hes_record(line);
    hes_trace.phase=0;
}
// Publish only the current cable's last completed step to the USB window.
// No monitor identifiers or addresses. USB reporting must not take a DP lock.
static uint64_t hes_dp_step;
unsigned hes_dp_link_stage(unsigned expected);
unsigned hes_dp_link_stage(unsigned expected)
{
    const uint64_t word=__atomic_load_n(&hes_dp_step,__ATOMIC_ACQUIRE);
    return expected && (unsigned)(word>>32)==expected?(unsigned)word:0;
}
static void hes_trace_phase(unsigned phase)
{
    __atomic_store_n(&hes_dp_step,((uint64_t)hes_port<<32)|phase,__ATOMIC_RELEASE);
    hes_trace.phase=phase;
    hes_trace.attempts=hes_attempts;
    hes_trace.mode=hes_mode&0x3ff;
    hes_trace.bad=hes_bad_aux;
    hes_trace.aux=dp?dp->xfers:0;
    hes_trace.blocks=dp?dp->eblocks:0;
    hes_trace.tmds=dp?dp->ml.tmds_max_khz:0;
    hes_trace.ln=dp && dp->lk.up?dp->lk.lanes:0;
    hes_trace.rate=dp && dp->lk.up?dp->lk.rate_khz:0;
}
static void hes_link_report(unsigned stage)
{
    if(stage)hes_trace_phase(stage>=90?PH_STOP:stage==6?PH_SCAN:
        stage==4?PH_LOST:stage==1 || stage==3?PH_UP:hes_phase);
    char line[144];
    const struct iceland_dp_link *k=dp?&dp->lk:NULL;
    const struct iceland_dp_mode *m=k && k->up && k->chosen<k->n_modes?&k->modes[k->chosen]:NULL;
    snprintf(line,sizeof(line),"MARK DAILY DPLINK %u %u %u %u %u %u %u %u %u",
        stage,hes_mode,hes_attempts,dp?dp->xfers:0,m?k->lanes:0,m?k->rate_khz:0,
        m?m->hdisplay:0,m?m->vdisplay:0,m?m->vrefresh_mhz:0);
    hes_record(line);
}
static bool hes_link_init(void)
{
    if (dp) return true;
    // Keep one unpublished object across early map/lock failures. No
    // other thread sees the device until every window and lock is ready.
    static struct dp4 *building;
    static lck_grp_t *group;
    if(!building)building=kalloc_data(sizeof(*building),Z_WAITOK|Z_ZERO);
    struct dp4 *d=building;
    if (!d || !hes_maps(d)) return false;
    if (!group)group=lck_grp_alloc_init("HES DisplayPort",LCK_GRP_ATTR_NULL);
    if (!group) return false;
    d->mtx=lck_mtx_alloc_init(group,LCK_ATTR_NULL);
    if (!d->mtx) return false;
    d->req=~0ull;
    d->ml.chosen=d->ml.preferred=d->rate_try=~0u;
    d->ml.version=ICEDP_MODES_VERSION;
    d->rate_cap=2; // HBR2. Do not request HBR3 with 5.4G PLL values.
    d->s3=d->out=1;
    d->bits=DP_CLK|DP_PHY|DP_SBU|DP_AUX|DP_EDID;
    __atomic_store_n(&dp,d,__ATOMIC_RELEASE);
    building=NULL;
    return true;
}
static void hes_link_down(void)
{
    __atomic_store_n(&dp->req,~0ull,__ATOMIC_RELEASE);
    if (!hes_current_connector()) dp->gone=true;
    snd_new_sink();
    s2_down("detach");
    hes_link_report(0);
}
static uint64_t headRetry;
static unsigned headFailures;
bool hes_dp_link_end(void)
{
    headRetry=0;headFailures=0;
    if (dp && !hes_fault){
        lck_mtx_lock(dp->mtx);
        if (dp->up || dp->done) hes_link_down();
        lck_mtx_unlock(dp->mtx);
    }
    if (hes_fault) hes_link_report(90+hes_fault);
    __atomic_store_n(&hes_dp_step,0ull,__ATOMIC_RELEASE);
    hes_port=hes_mode=hes_last=hes_attempts=hes_failures=0;
    __atomic_store_n(&hes_stalled,0u,__ATOMIC_RELEASE);
    hes_retry=hes_check=0;
    return !hes_fault;
}
static bool hes_link_ok(void)
{
    uint8_t s[6];
    // A dock may keep HPD high across a downstream monitor change.
    if (aux_try(true,true,0x200,s,6)) return false;
    if((dp->dpcd[5]&1) && !(s[0]&0xbf))return false;
    if (s[4]&0x40) return false; // DOWNSTREAM_PORT_STATUS_CHANGED
    return cr_ok(s+2,dp->s3_ln) && eq_ok(s+2,dp->s3_ln);
}
bool hes_dp_link_update(unsigned expected,unsigned mode,bool superspeed)
{
    if (hes_fault) return false;
    if (!(mode&0x200) || mode!=hes_dp_state(expected)){
        if (hes_port && !(hes_dp_state(hes_port)&0x200)) return hes_dp_link_end();
        return true;
    }
    if (hes_port && (expected!=hes_port || ((mode^hes_mode)&0x1ff) || hes_ss!=superspeed)){
        if (!hes_dp_link_end()) return false;
    }
    hes_port=expected;
    hes_mode=mode;
    hes_ss=superspeed;
    const uint64_t now=now_ms();
    if(now<headRetry)return true;
    if (!hes_external_start() || !hes_dp_scanout_ready()){
        if (dp && dp->up) return hes_dp_link_end();
        hes_trace_phase(PH_HEAD);
        headRetry=now+(250u<<headFailures);
        if(headFailures<5)++headFailures;
        return true;
    }
    headRetry=0;headFailures=0;
    if (!dp){
        // Before the first MMIO access there is no PHY, AUX or DMA
        // lease to quarantine. Keep the host running and permit a clean
        // return to peripheral mode even if setup never succeeds.
        if(hes_attempts>=3 || now<hes_retry)return true;
        if(!hes_link_init()){
            ++hes_attempts;
            hes_retry=now+300*hes_attempts;
            hes_link_report(93);
            return true;
        }
        hes_attempts=0;
        hes_retry=0;
    }
    const bool irq=(mode&0x400) && hes_last!=mode;
    hes_last=mode;
    lck_mtx_lock(dp->mtx);
    if (irq) hes_retry=hes_attempts=hes_failures=0;
    if (__atomic_exchange_n(&hes_stalled,0u,__ATOMIC_ACQ_REL) && dp->lk.up){
        hes_link_report(6);
        hes_link_down();
        if(++hes_failures<2)hes_retry=now_ms()+300;
        else hes_attempts=3; // a fresh HPD or unplug is needed after two stalls
    }
    if (!hes_fault && dp->lk.up && (irq || now>=hes_check)){
        hes_check=now+3000;
        if (!hes_link_ok()){
            hes_link_report(4);
            hes_link_down();
            hes_retry=now+150;
        }
    }
    if (!hes_fault && dp->lk.up){
        const uint64_t empty=((uint64_t)dp->lk.seq<<32)|~0u;
        const uint64_t pending=__atomic_exchange_n(&dp->req,empty,__ATOMIC_ACQ_REL);
        const uint32_t req=(uint32_t)pending;
        if ((pending>>32)==dp->lk.seq && req<dp->ml.count && req!=dp->s3_idx && hes_current_connector()){
            s3_setmode(req);
            hes_link_report(dp->lk.up?3:5);
        }
    }
    if (!hes_fault && !dp->lk.up && now>=hes_retry && hes_attempts<3 && hes_current_connector()){
        if (dp->up) hes_link_down();
        if (!hes_fault){
            ++hes_attempts;
            dp->mux=(mode>>6)&3;
            dp->pin=mode&63;
            dp->gone=false;
            dp->xfers=dp->eblocks=dp->ml.tmds_max_khz=hes_bad_aux=0;
            hes_phase=PH_CLOCK;
            s2_up();
            if (dp->lk.up && hes_current_connector()){
                hes_link_report(1);
                hes_attempts=0;
                hes_check=now_ms()+3000;
            }else{
                if (dp->up && !hes_fault) hes_link_down();
                hes_link_report(2);
                // A branch can keep upstream HPD asserted while all its
                // downstream ports are empty. Retry on its HPD IRQ.
                hes_retry=now_ms()+300*hes_attempts;
            }
        }
    }
    snd_service();
    lck_mtx_unlock(dp->mtx);
    return !hes_fault;
}
