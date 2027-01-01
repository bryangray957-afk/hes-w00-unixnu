// SPDX-License-Identifier: BSD-2-Clause-Patent
extern "C" bool hes_mic_hw_stop(void) {
    bool ok=true;
    if(gMic.decStarted) {
        hes_mic_hw_set_mute(1);
        hes_mic_hw_hpf_settle();
        regUpd(gMic.txm,kTxmTx2PathCtl,0x20u,0);
    }
    if(route.ports) {
        // Switch to a disabled bank, then clear the old one too.
        gMic.curBank=regRd(gMic.swr,kSwrMcpStatus)&1u;
        if(!swrEnablePorts(gMic.curBank^1u,false) || !swrBankSwitch())ok=false;
        if(!swrEnablePorts(gMic.curBank^1u,false))ok=false;
    }
    while(route.ncodec) {
        const auto &v=route.codec[--route.ncodec];
        if(!cdcField(v.reg,v.mask,v.was))ok=false;
    }
    if(route.ownMaster) {
        regWr(gMic.swr,kSwrCompCfg,0);
        regWr(gMic.swr,kSwrClkCtrl,0);
    }
    if(route.ownReset)regWr(gMic.tlmm161,4,0);
    while(route.saved) {
        const auto &p=route.pins[--route.saved];
        regUpd(*p.win,p.offset,p.mask,p.was);
    }
    route={};
    gMic.prepared=gMic.decStarted=false;
    gMic.txDev=0;
    gMic.hpfFound=2;
    return ok;
}

// The DSP clock state is unknown after a transport reset. Only touch TLMM,
// and only if this driver took the codec out of reset. Never reuse that run.
extern "C" void hes_mic_hw_lost(void){
    if(route.ownReset && gMic.tlmm161.va)regWr(gMic.tlmm161,4,0);
}
