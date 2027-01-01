// SPDX-License-Identifier: BSD-2-Clause-Patent
// HES integration: immutable Stage-1 tables for owned Normal-NC backing.
// Descriptor format follows package/HesWireless/HesWcn7850Tables.c.
#pragma once
#include <stddef.h>
#include <stdint.h>
#include <string.h>

namespace heswifi {
constexpr uint64_t kOwnedIova = UINT64_C(0x98000000);
constexpr uint32_t kOwnedMaxBytes = 128u << 20;
struct OwnedTableMap {
    uint64_t ttbr0, iova, physical;
    size_t bytes, tableBytes;
};

inline size_t ownedTableBytes(size_t bytes) {
    if (bytes < 8192 || bytes > kOwnedMaxBytes || (bytes & 4095)) return 0;
    // One L1, one L2, and one L3 per covered 2 MiB. Page zero of
    // the arena is the DesignWare iMSI sink, with the same NC attributes.
    return (2 + (bytes + (1u << 21) - 1) / (1u << 21)) * 4096;
}
inline bool ownedPhysicalSpan(uint64_t pa, size_t bytes) {
    const uint64_t limit = UINT64_C(1) << 40;
    return pa && !(pa & 4095) && pa < limit && bytes <= limit - pa;
}
inline bool ownedOverlap(uint64_t a, size_t n, uint64_t b, size_t m) {
    return a <= b ? b - a < n : a - b < m;
}
inline void ownedPut64(uint8_t *to, uint64_t value) {
    for (unsigned i = 0; i < 8; ++i) to[i] = uint8_t(value >> (8 * i));
}

// Caller supplies disjoint owned, contiguous, pinned NC allocations. No MMIO
// or hardware ownership changes occur here. A failed build changes neither
// storage nor out. The complete table allocation must remain pinned for the
// lifetime of the SMMU context, including uncertain hardware teardown.
inline bool buildOwnedTables(uint8_t *storage, size_t cap, uint64_t tablePa,
                             uint64_t arenaPa, size_t bytes, OwnedTableMap *out) {
    const size_t need = ownedTableBytes(bytes);
    const uintptr_t start = reinterpret_cast<uintptr_t>(storage);
    if (!need || !storage || !out || (start & 4095) || cap < need ||
        start > UINTPTR_MAX - need ||
        ownedOverlap(start, need, reinterpret_cast<uintptr_t>(out), sizeof(*out)) ||
        !ownedPhysicalSpan(tablePa, need) || !ownedPhysicalSpan(arenaPa, bytes) ||
        ownedOverlap(tablePa, need, arenaPa, bytes)) return false;

    // 36-bit input, 40-bit output, 4 KiB granule, starting at L1.
    // Attr0=Normal-NC (MAIR=0x44), outer shareable, AF, nG, RW, XN.
    const uint64_t leaf = UINT64_C(3) | (UINT64_C(1) << 6) |
        (UINT64_C(2) << 8) | (UINT64_C(1) << 10) | (UINT64_C(1) << 11) |
        (UINT64_C(3) << 53);
    memset(storage, 0, need);
    ownedPut64(storage + (kOwnedIova >> 30) * 8, (tablePa + 4096) | 3);
    const size_t count = need / 4096 - 2;
    for (size_t i = 0; i < count; ++i)
        ownedPut64(storage + 4096 + (((kOwnedIova >> 21) + i) & 511) * 8,
                   (tablePa + (i + 2) * 4096) | 3);
    for (size_t i = 0; i < bytes / 4096; ++i) {
        const uint64_t va = kOwnedIova + i * 4096;
        const size_t table = 2 + ((va >> 21) - (kOwnedIova >> 21));
        ownedPut64(storage + table * 4096 + ((va >> 12) & 511) * 8,
                   (arenaPa + i * 4096) | leaf);
    }
    *out = {tablePa, kOwnedIova, arenaPa, bytes, need};
    return true;
}
}
