// SPDX-License-Identifier: BSD-2-Clause-Patent
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include "../package/HesC4.h"

int main() {
    constexpr uint64_t hz = 19200000ull; // SM8850P arch timer 19.2 MHz
    // Retention-only states (bit 30 == 0)
    static_assert((hesc4::state & (1u << 30)) == 0);
    static_assert((hesc4::cl5State & (1u << 30)) == 0);
    static_assert(hesc4::cl5State == 0x1000054u);

    const uint64_t c4E = hesc4::minimum(hz, 1);
    const uint64_t c4P = hesc4::minimum(hz, 7);
    const uint64_t deep = hesc4::deepMinimum(hz);
    assert(c4E == 10752ull);
    assert(c4P == 13172ull);
    assert(deep == 182400ull); // 9.5 ms >= 9144 us live.dtb CL5 residency

    // Routability
    assert(!hesc4::routable(0, 0xffu, 0xffu)); // CPU0 never enters retention
    assert(hesc4::routable(1, 0xffu, 0xfeu));
    assert(!hesc4::routable(1, 0x7fu, 0xfeu)); // not all CPUs online
    assert(!hesc4::routable(3, 0xffu, 0xf6u)); // missing SGI delivery proof

    // Eligibility
    assert(hesc4::eligible(1, 0x80, 1, 0x90, 1023, 50000, 10000, c4E));
    assert(!hesc4::eligible(1, 0x00, 1, 0x90, 1023, 50000, 10000, c4E)); // IRQ unmasked
    assert(!hesc4::eligible(1, 0x80, 1, 0x80, 1023, 50000, 10000, c4E)); // PMR too low
    assert(!hesc4::eligible(1, 0x80, 1, 0x90, 27, 50000, 10000, c4E));   // pending timer
    assert(!hesc4::eligible(1, 0x80, 1, 0x90, 1023, 15000, 10000, c4E)); // below C4 min

    // selectState: active/screen-on stays in C4; dark-screen + deepAllowed + >=9.5 ms picks CL5
    assert(hesc4::selectState(false, true, deep + 1000, c4E, deep) == hesc4::state);
    assert(hesc4::selectState(true, true, deep - 1, c4E, deep) == hesc4::state);
    assert(hesc4::selectState(true, true, deep, c4E, deep) == hesc4::cl5State);
    assert(hesc4::selectState(true, false, deep + 10000, c4E, deep) == hesc4::state);
    assert(hesc4::selectState(true, true, c4E - 1, c4E, deep) == 0u);
    assert(hesc4::selectState(false, false, c4P, c4P, deep) == hesc4::state);

    puts("HES deep-sleep (C4 + CL5 retention): thresholds/routing/eligibility/selectState OK");
    return 0;
}
