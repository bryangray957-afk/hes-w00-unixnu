// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include "UpstreamHesFan.h"

// Adapter around the pinned Honor Capture algorithm. Each timestamp is
// taken after the actual SPMI read; delayed or failed reads are not edges.
struct HesFanTachReadout {
    int rpm = -1;
    unsigned samples = 0, periods = 0;
    uint64_t elapsed_us = 0, observed_us = 0;
};
template<class Read, class Clock, class Delay>
HesFanTachReadout hes_fan_tach_capture(Read read, Clock clock, Delay delay, bool requireStill = false)
{
    using hes::chassis::Capture;
    Capture capture;
    HesFanTachReadout out;
    const uint64_t start = clock();
    for (unsigned i = 0; i < 150; ++i) {
        uint8_t level = 0;
        if (!read(level)) return out;
        const uint64_t when = clock();
        if (when < start) return out;
        ++out.samples;
        out.elapsed_us = when - start;
        if (requireStill && capture.started && capture.high != bool(level & 1U)) return out;
        const bool more = capture.add(when, (level & 1U) != 0U);
        out.periods = capture.periods;
        out.observed_us = capture.observed;
        if (!more || out.elapsed_us >= Capture::length) {
            out.rpm = capture.rpm(out.elapsed_us >= Capture::length);
            return out;
        }
        delay(220);
    }
    out.rpm = capture.rpm(false);
    return out;
}

template<class ReadRegister, class Clock, class Delay>
HesFanTachReadout hes_fan_tach_gpio_capture(ReadRegister read, Clock clock, Delay delay,
                                         bool requireStill = false)
{
    // INT_RT_STS is the instantaneous input. STATUS1 (0x08) is not FG.
    return hes_fan_tach_capture([&](uint8_t &level) { return read(0x10U, level); },
                                clock, delay, requireStill);
}
