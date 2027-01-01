// Only called under the same publication lock as submit and VM changes.
// A busy queue is deferred. Never discard asynchronous firmware events.
static unsigned hesVoteStatus;
#if defined(HES_BALDUR_DVFS) || defined(HES_MOTION_GPU)
// The existing A840 power-up code sets XO0 to CX busy, just as on
// Baldur. Reading it never consumes an HFI event or takes the VM lock.
extern "C" uint64_t hes_gpu_busy_ticks(){
    if(__atomic_load_n(&hesVoteStatus,__ATOMIC_ACQUIRE)>>16)return 0;
    return gpuDcvsBusyTicks();
}
#endif
extern "C" unsigned hes_panel_gpu(){
    return __atomic_load_n(&hesVoteStatus,__ATOMIC_ACQUIRE);
}
extern "C" bool hesGmuUiVote(unsigned mode) {
    static unsigned current=0, logged=0;
    static bool disabled=false;
#ifdef HES_BALDUR_DVFS
    constexpr unsigned maxMode=5;
#elif defined(HES_BALDUR_DESKTOP)
#ifdef HES_FRAME_BW
    static bool bandwidthRejected=false;
#ifdef HES_MOTION_GPU
#ifdef HES_PERF
    // Mode 8 is the sustained-compute OPP18 / BW11 vote (1200 MHz, 20.83 GB/s).
    constexpr unsigned maxMode=8;
    static bool motionRejected=false,stepRejected=false,computeRejected=false;
    if(mode==8 && computeRejected)mode=2;
#else
    constexpr unsigned maxMode=7;
    static bool motionRejected=false,stepRejected=false;
#endif
    if(mode==6 && (motionRejected || bandwidthRejected))mode=2;
    if(mode==7 && (stepRejected || bandwidthRejected))mode=2;
#else
    constexpr unsigned maxMode=5;
#endif
    if(bandwidthRejected && (mode==4 || mode==5))mode-=3;
#else
    constexpr unsigned maxMode=3;
#endif
    static bool idleRejected=false;
    const bool idle=mode==3;
    if(idle && (idleRejected || (current && current!=3) || disabled || gHfi.poisoned))
        return false;
#else
    constexpr unsigned maxMode=2;
#endif
    if(disabled || gHfi.poisoned || mode>maxMode || mode==current)return true;
    if(!hesSchedPort || !gHfi.shared || gHfi.pending_header || !hesRenderer.active ||
       hesRenderer.events.retired!=hesRenderer.ts)return false;
    HesSched::acquire();
    if(gHfi.shared[28]!=gHfi.shared[29])return false;
    unsigned level=mode==2?11u:mode==1?7u:gM6.t.perf_index;
    unsigned bw=mode?ihf_gpu_levels[level].bw:gM6.t.bw_index;
#ifdef HES_BALDUR_DVFS
    if(mode>=3){
        level=mode+10;
        bw=mode==5?10u:mode==4?9u:ihf_gpu_levels[level].bw;
    }
#elif defined(HES_BALDUR_DESKTOP)
#ifdef HES_FRAME_BW
    // Modes 4/5 are the existing UI clocks paired with Honor's bus-max.
    if(mode==4 || mode==5){
        level=mode==4?7u:11u;
        bw=mode==4?5u:7u;
    }
#ifdef HES_MOTION_GPU
    // R176e UI frequency, limited to the bus-max of the Honor .117 bin.
    if(mode==6){level=14;bw=9;}
    // Honor .117 OPP 13. Its bus ceiling is identical to OPP 14.
    if(mode==7){level=13;bw=9;}
#ifdef HES_PERF
    // Sustained compute: .117 OPP 18 with bus-max 11 (1200 MHz, 20.83 GB/s).
    if(mode==8){level=18;bw=11;}
#endif
#endif
#endif
    // HES .117 pwrlevels-1. Keep the same nonzero bandwidth index as
    // boot. Never request power collapse or drop the GMU's GPU_SET hold.
    const bool leaving=current==3;
    if(idle){
        if(gM6.t.perf_index!=3 || gM6.t.bw_index!=1 || ihf_gpu_levels[1].bw!=1)return false;
        level=1;
        bw=1;
    }
#endif
    HesSched::Report report{};
    auto rc=HesSched::uiVote(gHfi,*hesSchedPort,report,level,bw);
#if defined(HES_BALDUR_DESKTOP) && !defined(HES_BALDUR_DVFS)
#ifdef HES_FRAME_BW
#ifdef HES_MOTION_GPU
#ifdef HES_PERF
    if(mode==8 && rc==HesSched::Rejected){
        // A matched refusal retires only the compute boost. Never disable
        // ordinary UI votes or replay over a timeout / unexpected HFI reply.
        computeRejected=true;
        hes_record("MARK GMU compute denied");
        if(current==2)return true;
        mode=2;level=11;bw=ihf_gpu_levels[level].bw;
        report={};
        rc=HesSched::uiVote(gHfi,*hesSchedPort,report,level,bw);
    }
#endif
    if((mode==6 || mode==7) && rc==HesSched::Rejected){
        // A matching, consumed rejection permits one fallback. Never
        // replay a request after a timeout or an unexpected HFI reply.
        if(mode==7){stepRejected=true;hes_record("MARK GMU 826 denied");}
        else{motionRejected=true;hes_record("MARK GMU motion denied");}
        if(current==2)return true;
        mode=2;level=11;bw=ihf_gpu_levels[level].bw;
        report={};
        rc=HesSched::uiVote(gHfi,*hesSchedPort,report,level,bw);
    }
#endif
    if((mode==4 || mode==5) && rc==HesSched::Rejected){
        // Only a consumed, matched refusal is safe to retry. Keep the
        // normal UI vote and permanently retire this optional feature.
        bandwidthRejected=true;
        hes_record("MARK GMU DDR denied");
        mode-=3;
        if(mode==current)return true;
        bw=ihf_gpu_levels[level].bw;
        report={};
        rc=HesSched::uiVote(gHfi,*hesSchedPort,report,level,bw);
    }
#endif
    if(idle && rc==HesSched::Rejected){
        // The original level remains acknowledged. A matched rejection is
        // not a transport failure and must not disable later UI boosts.
        idleRejected=true;
        hes_record("MARK GMU QUIET denied");
        return false;
    }
#endif
    if(rc==HesSched::Ack)current=mode;
    else {
        disabled=true;
        if(rc!=HesSched::Rejected)gHfi.poisoned=1;
        else if(current && (mode || current>2)){
            // The rejection was matched and consumed. Allow exactly one
            // restore, only on a clean channel, before disabling UI votes.
            HesSched::Report restore{};
            auto back=HesSched::uiVote(gHfi,*hesSchedPort,restore,gM6.t.perf_index,gM6.t.bw_index);
            if(back==HesSched::Ack)current=0;
            else if(back!=HesSched::Rejected)gHfi.poisoned=1;
            hes_record(back==HesSched::Ack?"MARK GMU vote restored":"MARK GMU vote restore failed");
        }
    }
    __atomic_store_n(&hesVoteStatus,rc==HesSched::Ack?(level|(bw<<8)):(unsigned(rc)<<16),__ATOMIC_RELEASE);
#ifdef HES_BALDUR_DVFS
    static unsigned seen;
    const bool first=rc==HesSched::Ack && mode>=3 && !(seen&(1u<<mode));
    if(first)seen|=1u<<mode;
#elif defined(HES_BALDUR_DESKTOP)
    static unsigned transitions;
    bool first=rc==HesSched::Ack && (idle || leaving) && transitions++<16;
    if(first)hes_record(idle?"MARK GMU QUIET entered":"MARK GMU QUIET left");
#ifdef HES_FRAME_BW
    static unsigned reported;
    if(rc==HesSched::Ack && mode>=4 && !(reported&(1u<<mode))){
        reported|=1u<<mode;
        first=true;
    }
#endif
#else
    const bool first=false;
#endif
    if(logged<12 || first || disabled){
        ++logged;
        char line[96];
        snprintf(line,sizeof line,"MARK GMU vote level=%u bw=%u rc=%u rx=%x data=%x st=%x",
                 level,bw,unsigned(rc),report.rx,report.data,report.status);
        hes_record(line);
    }
    return true;
}
