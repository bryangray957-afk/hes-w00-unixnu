// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include "IcelandGpuBoard.h"

// Adapted from UniXNU-baldur R175t. HES .117 gpucc-canoe.ko
// gx_clkctl_gx_gdsc + 0x634 holds 2,2,15. CX uses a different wait.
extern "C++" {
namespace HesGx {
constexpr uint32_t fields = IG_GDSC_WAIT_MASK | IG_GDSC_RETAIN_FF;
constexpr uint32_t waits = (2u << 20) | (2u << 16) | (15u << 12) | IG_GDSC_RETAIN_FF;
static_assert(IG_GXCC_PAGE + IG_GX_GDSCR == 0x3d68024 && IG_GX_CFG_GDSCR == IG_GX_GDSCR + 4);
static_assert(fields == 0xfff800 && !(fields & (IG_GDSC_HW_CONTROL | IG_GDSC_SW_OVERRIDE |
                                                IG_GDSC_SW_COLLAPSE | IG_GDSC_PWR_ON)));
enum Result : unsigned { Skipped, Ready, Applied, WriteError, ReadError, Mismatch };

template<class Read, class Write>
static Result configure(bool ack, uint32_t power, uint32_t &word, uint32_t &cfg,
                        Read read, Write write) {
    if (!ack || (power & 3u) || word == UINT32_MAX || cfg == UINT32_MAX ||
        (word & IG_GDSC_SW_COLLAPSE) || !ig_gx_on(word, cfg)) return Skipped;
    const uint32_t next = (word & ~fields) | waits;
    if (next == word) return Ready;
    // GMU holds GPU_SET for the whole operation. Never retry a failed
    // write or release the vote to force an idle transition.
    if (write(nullptr, IG_WIN_GXCC, IG_GX_GDSCR, next)) return WriteError;
    if (read(nullptr, IG_WIN_GXCC, IG_GX_GDSCR, &word) ||
        read(nullptr, IG_WIN_GXCC, IG_GX_CFG_GDSCR, &cfg)) return ReadError;
    if (word == UINT32_MAX || cfg == UINT32_MAX || !ig_gx_on(word, cfg) ||
        (word & (fields | IG_GDSC_SW_COLLAPSE)) != waits) return Mismatch;
    return Applied;
}
}
}
