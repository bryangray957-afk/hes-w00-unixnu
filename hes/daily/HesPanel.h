#pragma once
// Shared between the display gate, IOKit and the optional guest panel.
// Keep former automatic-mode values reserved for older clients. Only levels and blank are accepted.
enum {
    HesLevelMask=31, HesAutomatic=32, HesDark=64, HesBusy=128,
    HesDisplay=256, HesKeys=512, HesSensor=1024, HesFailed=2048,
    HesAutoOn=32, HesAutoOff=33, HesBlank=34, HesMaxLevel=16
};
enum {
    HesJoinIdle, HesJoinWait, HesJoinSearch, HesJoinAuth,
    HesJoinRejected, HesJoinTimeout, HesJoinInvalid
};
#ifdef KERNEL
extern "C" {
extern unsigned hes_panel_request,hes_panel_status,hes_panel_position;
}
#endif
