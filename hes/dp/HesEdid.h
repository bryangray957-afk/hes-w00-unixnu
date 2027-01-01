// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <stdint.h>

// Private C/C++ boundary for BaldurDpModes.inc. This is per-connector
// scratch allocated once with the link, never on a kernel thread's stack.
struct BaldurDpTiming {
    uint32_t width, height, refresh_hz, pclk_khz;
    uint16_t h_front_porch, h_sync_width, h_back_porch;
    uint16_t v_front_porch, v_sync_width, v_back_porch;
    uint8_t hsync_pos, vsync_pos;
};
#define HES_EDID_TIMINGS 112u
#ifdef __cplusplus
extern "C"
#endif
unsigned hes_dp_timings(const uint8_t *, unsigned, struct BaldurDpTiming *, unsigned);
