#pragma once
#include <stddef.h>
#include <stdint.h>
namespace hesufs {
struct TlbRange { uint64_t bus; size_t bytes; };
// Caller holds the context lock, publishes coherent table writes before
// entry and keeps the lease until completion. Never invalidate globally.
template <class IO> bool syncAsid(IO &io, unsigned asid) {
    if (asid > 255 || !io.contextOwned(asid))
        return false;
    io.contextWrite(0x610, asid);
    io.contextWrite(0x7f0, UINT32_MAX);
    for (unsigned delay = 1; delay <= 1024; delay <<= 1) {
        for (unsigned spin = 0; spin < 10; spin++) {
            uint32_t status = io.contextRead(0x7f4);
            if (!status)
                return io.contextOwned(asid);
            if (status != 1)
                return false;
        }
        if (delay == 1024 || !io.waitUs(delay) || !io.contextOwned(asid))
            return false;
    }
    return false;
}
// Leaf-only invalidation limit from upstream ArmSmmu4K / Linux io-pgtable-arm:
// TLBIASID empties the whole ASID TLB (every other active lease), so releases
// of at most 512 4 KiB leaves use one TLBIVAL per page and keep the rest.
// Larger or malformed ranges fall back to the ASID invalidation above.
template <class IO> bool syncAsidPages(IO &io, unsigned asid,
                                         const TlbRange *ranges, unsigned count,
                                         unsigned leafBudget = 512) {
    if (asid > 255 || !ranges || !count || !io.contextOwned(asid))
        return false;
    bool leaf = true;
    size_t pages = 0;
    for (unsigned i = 0; leaf && i < count; i++) {
        const TlbRange &r = ranges[i];
        if (!r.bytes || (r.bus & 4095) || (r.bytes & 4095) ||
            r.bus >= (uint64_t(1) << 56) || r.bytes > (uint64_t(1) << 56) - r.bus ||
            r.bytes / 4096 > 512u - pages) {
            leaf = false;
            break;
        }
        pages += size_t(r.bytes / 4096);
    }
    // A dedicated context may choose a lower write budget. Bound an
    // entire joined revoke, not each slice. TLBIASID only drops cached
    // translations in this context, including any still-live leases.
    if (leaf && pages <= leafBudget) {
        for (unsigned i = 0; i < count; i++) {
            const TlbRange &r = ranges[i];
            for (size_t off = 0; off < r.bytes; off += 4096) {
                const uint64_t va = ((r.bus + off) >> 12) & ((uint64_t(1) << 44) - 1);
                io.tlbInvalidateLeaf(va | (uint64_t(asid) << 48));
            }
        }
        io.contextFence();
    } else {
        io.contextWrite(0x610, asid);
    }
    io.contextWrite(0x7f0, UINT32_MAX);
    for (unsigned delay = 1; delay <= 1024; delay <<= 1) {
        for (unsigned spin = 0; spin < 10; spin++) {
            uint32_t status = io.contextRead(0x7f4);
            if (!status)
                return io.contextOwned(asid);
            if (status != 1)
                return false;
        }
        if (delay == 1024 || !io.waitUs(delay) || !io.contextOwned(asid))
            return false;
    }
    return false;
}
} // namespace hesufs
