// HES-W00 HD224 only. A zero selection means the existing idle/active policy.
#pragma once
#include <stdint.h>
#define HES_REFRESH_SET "HESRefreshMode"
#define HES_REFRESH_KEEP "HESRefreshKeep"
#define HES_REFRESH_STATUS "HESRefreshStatus"
#define HES_REFRESH_RATES 60,90,120,165,185,240
enum { HesRateOff, HesRateReady, HesRatePending, HesRateTrial, HesRateReverted,
       HesRateRestoring, HesRateDark, HesRateUnconfirmed };
static inline int hes_valid_selection(uint64_t hz){
    return !hz || hz==60 || hz==90 || hz==120 || hz==165 || hz==185 || hz==240;
}
// A single atomic property prevents a stale preview token being combined
// with the displayed rate from a different selection.
static inline unsigned hes_rate_mode(uint64_t s){return (unsigned)(s&255);}
static inline unsigned hes_rate_actual(uint64_t s){return (unsigned)((s>>8)&255);}
static inline unsigned hes_rate_state(uint64_t s){return (unsigned)((s>>16)&255);}
static inline unsigned hes_rate_seconds(uint64_t s){return (unsigned)((s>>24)&255);}
static inline unsigned hes_rate_ticket(uint64_t s){return (unsigned)(s>>32);}
