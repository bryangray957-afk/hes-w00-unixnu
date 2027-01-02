#pragma once
#include <stdint.h>
#include "HesUnixnuBase.h"
namespace hesstore {
// Geometry specific to the HES-W00 unixnu partition and 16 GiB seed.
// The caller must verify live GPT and SHNGROOT pins before using any device.
constexpr uint64_t begin = heslba::base, end = 124619264, reserve = 262144;
constexpr uint64_t pages = 4194304;
constexpr uint64_t blocks = pages + (pages + 32767)/32768 + 1;
constexpr uint64_t first = end - reserve - blocks;
static_assert(first >= begin + 17603493888ULL/4096 + 1024, "root guard");
}
