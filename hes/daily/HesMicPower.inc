// SPDX-License-Identifier: BSD-2-Clause-Patent
// The capture worker is the sole owner. The main speaker path does not use
// this SoundWire bus. Never lower the board's shared LDO or BOB supplies.
struct MicRouting {
    struct Field {uint16_t reg;uint8_t mask,was;};
    struct Saved {const RegWin *win;uint32_t offset,mask,was;};
    Saved pins[40];
    Field codec[64];
    unsigned saved,ncodec;
    bool ownReset,ownMaster,ports,allowWrites;
} route;

bool remember(const RegWin &w,uint32_t off,uint32_t mask) {
    if(route.saved==sizeof(route.pins)/sizeof(route.pins[0]))return false;
    route.pins[route.saved++]={&w,off,mask,regRd(w,off)&mask};
    return true;
}
bool rememberPath() {
    struct Reg {uint32_t off,mask;};
    constexpr Reg va[]={{0,1},{4,3},{8,1},{0x80,2}};
    constexpr Reg tx[]={{0,1},{4,1},{8,3},{0x90,1}};
    // Save clock enables before changing them. Read the decimator only
    // once MCLK is present. Clock and reset edits unwind in reverse order.
    for(auto r:va)if(!remember(gMic.va,r.off,r.mask))return false;
    for(auto r:tx)if(!remember(gMic.txm,r.off,r.mask))return false;
    return true;
}
bool rememberDecimator() {
    if(regRd(gMic.txm,kTxmTx2PathCtl)&0x20u)return false;
    for(unsigned i=0;i<3;++i)if(!remember(gMic.va,0xd0u+4u*i,0xee))return false;
    for(unsigned i=0;i<2;++i)if(!remember(gMic.txm,0xd0u+4u*i,~0u))return false;
    return remember(gMic.txm,kTxmAdcMux2Cfg0,15) && remember(gMic.txm,kTxmAdcMux2Cfg1,3)
        && remember(gMic.txm,kTxmTx2PathCtl,63) && remember(gMic.txm,kTxmTx2PathCfg0,0xe6)
        && remember(gMic.txm,kTxmTx2VolCtl,0xff) && remember(gMic.txm,kTxmTx2PathSec2,3)
        && remember(gMic.txm,kTxmTx2PathSec7,0x3f);
}
bool powerOnWcd9395() {
    if(!mapWin(kTlmmPhys+uint64_t(kWcdRstGpio)*4096,4096,gMic.tlmm161))return false;
    auto &rst=gMic.tlmm161;
    const uint32_t ctl=regRd(rst,0);
    if((ctl&0x3c) || ((ctl&kCtlEgpioPresent) && !(ctl&kCtlEgpioEnable)))return false;
    if(regRd(rst,4)&1u)return true;
    if(!iceland_rpmh_addr("L15B_E0") || !iceland_rpmh_addr("B1B_E0"))return false;
    if(iceland_rpmh_vote("L15B_E0",5,1800000,true) ||
       iceland_rpmh_vote("B1B_E0",-1,3296000,true))return false;
    if(!remember(rst,0,0x3ff) || !remember(rst,4,2))return false;
    route.ownReset=true;
    regWr(rst,4u,0u);
    regWr(rst,0u,(ctl&~0x3ffu)|kCtlOe|(7u<<6)|3u); // .117 reset, GPIO161, 16 mA pull-up
    IODelay(30);
    regWr(rst,4u,2u);
    IOSleep(1);
    return (regRd(rst,4u)&1u)!=0;
}

// Save only the fields we touch, including overlapping masks. Disable the
// ADC and bias before turning off TX and before the PRM clock release.
bool applyField(uint16_t reg,uint8_t mask,uint8_t field) {
    if(!route.allowWrites || !mask || route.ncodec==sizeof(route.codec)/sizeof(route.codec[0]))return false;
    int32_t old=swrRead(reg);
    if(old<0)return false;
    const unsigned shift=__builtin_ctz(unsigned(mask));
    const uint8_t prior=uint8_t((uint32_t(old)&mask)>>shift);
    if(prior==field)return true;
    route.codec[route.ncodec++]={reg,mask,prior};
    return cdcField(reg,mask,field);
}
