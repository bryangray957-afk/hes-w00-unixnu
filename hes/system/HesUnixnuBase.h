// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <stdint.h>

#ifndef HES_UNIXNU_BASE
#define HES_UNIXNU_BASE 57510400u
#endif

namespace heslba {
// 4 KiB LBA base of the device's unixnu partition (sda65 on HES-W00).
constexpr uint64_t base = uint64_t(HES_UNIXNU_BASE);
constexpr uint64_t os0 = base + 256ULL;
constexpr uint64_t os1 = base + 3538688ULL;
constexpr uint64_t sys1 = base + 4250880ULL;
constexpr uint64_t app1 = base + 4264192ULL;
constexpr uint64_t tab0a = app1;
constexpr uint64_t tab0b = base + 4291836ULL;
constexpr uint64_t tab1a = base + 4291840ULL;
constexpr uint64_t tab1b = base + 4297404ULL;
constexpr uint64_t tab2a = base + 4297472ULL;
constexpr uint64_t tab2b = base + 4297576ULL;

#if HES_UNIXNU_BASE == 57510400u
static_assert(os0 == 57510656ULL, "os0");
static_assert(os1 == 61049088ULL, "os1");
static_assert(sys1 == 61761280ULL, "sys1");
static_assert(app1 == 61774592ULL, "app1");
static_assert(tab0b == 61802236ULL, "tab0b");
static_assert(tab1a == 61802240ULL, "tab1a");
static_assert(tab1b == 61807804ULL, "tab1b");
static_assert(tab2a == 61807872ULL, "tab2a");
static_assert(tab2b == 61807976ULL, "tab2b");
#endif
} // namespace heslba
