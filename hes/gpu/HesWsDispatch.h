// SPDX-License-Identifier: MIT
#pragma once
#include <stdint.h>

// Snapshot the batch under the existing command-buffer lock. Upstream
// NativeMetal schedules handlers via a sealed FIFO on the callback queue.
// A handler alone need not hold the compositor's encoding thread. Retain
// all HES exclusions for segmented, signalling, shadow and display work.
struct HesWsDispatch {
    static unsigned flags(bool capture, bool present, bool waits, bool signals,
                          bool shadow, bool segmented, bool scheduled, bool error) {
        return unsigned(capture) | (unsigned(present)<<1) | (unsigned(waits)<<2) |
            (unsigned(signals)<<3) | (unsigned(shadow)<<4) | (unsigned(segmented)<<5) |
            (unsigned(scheduled)<<6) | (unsigned(error)<<7);
    }
    static bool async(unsigned flags,bool live) {
        return flags==0 || (flags==64 && live);
    }
};
