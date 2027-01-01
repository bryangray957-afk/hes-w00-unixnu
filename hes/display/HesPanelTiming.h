// HD224 TE is the low word of a 19.2 MHz reference. Use the selected
// mode at every consumer. Accepting either interval unconditionally
// could retire a surface when the panel changed rates unexpectedly.
#pragma once
#include <stdint.h>

namespace hesdpu::timing {
constexpr bool high(unsigned hz){return hz==90 || hz==120 || hz==165 || hz==185 || hz==240;}
constexpr bool active(unsigned hz){return hz==60 || high(hz);}
constexpr unsigned ticks(unsigned hz){return active(hz)?(19200000u+hz/2)/hz:0u;}
constexpr unsigned tolerance(unsigned hz){return ticks(hz)/50;}
constexpr uint64_t period(unsigned hz){return active(hz)?(1000000000ull+hz/2)/hz:0ull;}
constexpr uint64_t latchLimit(unsigned hz){return hz==60?4*period(hz):50000000ull;}
constexpr bool matches(unsigned dt,unsigned hz,unsigned steps=1){
    return active(hz) && steps && steps<=4 &&
           dt>=steps*(ticks(hz)-tolerance(hz)) && dt<=steps*(ticks(hz)+tolerance(hz));
}
}
