// HD224 TE is the low word of a 19.2 MHz reference. Use the selected
// mode at every consumer. Accepting either interval unconditionally
// could retire a surface when the panel changed rates unexpectedly.
#pragma once
#include <stdint.h>

namespace hesdpu::timing {
constexpr bool active(unsigned hz){return hz==120 || hz==165;}
constexpr unsigned ticks(unsigned hz){return hz==165?116364u:160000u;}
constexpr unsigned tolerance(unsigned hz){return hz==165?2327u:3200u;}
constexpr uint64_t period(unsigned hz){return hz==165?6060606ull:8333333ull;}
constexpr bool matches(unsigned dt,unsigned hz,unsigned steps=1){
    return active(hz) && steps && steps<=4 &&
           dt>=steps*(ticks(hz)-tolerance(hz)) && dt<=steps*(ticks(hz)+tolerance(hz));
}
}
