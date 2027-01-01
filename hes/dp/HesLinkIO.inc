// SPDX-License-Identifier: BSD-2-Clause-Patent
extern unsigned hes_dp_state(unsigned);
extern int hes_dp_aux_switch(bool,bool);
extern void hes_record(const char *);
extern bool hes_dp_scanout_ready(void);
extern bool hes_external_start(void);
void hes_dp_latch_failed(void);
static unsigned hes_stalled;
enum {
    PH_HEAD=1,PH_CLOCK,PH_PHY,PH_AUX_SELECT,PH_DPCD,PH_EDID,
    PH_MODES,PH_SINK,PH_PLL,PH_TRAIN,PH_PIXEL,PH_UP,PH_LOST,PH_SCAN,PH_STOP
};
static unsigned hes_phase,hes_bad_aux,hes_failures;
static struct {
    unsigned phase,attempts,mode,aux,bad,blocks,tmds,ln,rate;
} hes_trace;
void hes_dp_link_history(void);
void hes_dp_latch_failed(void){ __atomic_store_n(&hes_stalled,1u,__ATOMIC_RELEASE); }
extern bool hes_dp_scanout_busy(void);
extern void hes_dp_scanout_signal(void);

bool hes_dp_link_update(unsigned expected, unsigned mode, bool superspeed);
bool hes_dp_link_end(void);
static unsigned hes_port, hes_mode, hes_fault, hes_attempts;
static bool hes_aux, hes_ss;
static uint64_t hes_retry,hes_check;
static unsigned hes_last;
static bool hes_current_connector(void)
{
    const unsigned live=hes_dp_state(hes_port);
    return (live&0x200u) && !((live^hes_mode)&0x1ffu);
}

// One mapping per window for the life of the controller. Map on a 16K
// boundary including the offset, also valid with a 4K logical page.
static vm_offset_t hes_window(uint64_t pa, uint32_t n)
{
    const uint32_t off=pa&0x3fff;
    const vm_offset_t v=ml_io_map_unmappable(pa-off,(n+off+0x3fffu)&~0x3fffu,VM_WIMG_IO);
    return v?v+off:0;
}
static bool hes_maps(struct dp4 *d)
{
    // Mapping is lazy and the worker is the sole creator. Never allocate
    // aliases for the windows already obtained in an earlier attempt.
    if(!d->gcc27)d->gcc27=hes_window(GCC_DISP_AHB,4);
    if(!d->cc)d->cc=hes_window(DISPCC,0xa000);
    if(!d->dp)d->dp=hes_window(DP_AHB_PA,0x3000);
    if(!d->qmp)d->qmp=hes_window(QMP_PA,0x4000);
    if(!d->g50)d->g50=hes_window(GCC50_PA,0x20);
    if(!d->gusb)d->gusb=hes_window(GCCUSB_PA,0x78);
    if(!d->t60)d->t60=hes_window(TLMM_PA(60),8);
    if(!d->gcc27 || !d->cc || !d->dp || !d->qmp || !d->g50 || !d->gusb || !d->t60)return false;
    d->dpl=d->dp+(DP_LINK_PA-DP_AHB_PA);
    d->dpp0=d->dp+(DP_P0_PA-DP_AHB_PA);
    return true;
}
