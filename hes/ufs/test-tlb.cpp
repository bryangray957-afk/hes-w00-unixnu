#include "tlb.h"
#include <cassert>
struct Fake {
    unsigned writes = 0, reads = 0, busy = 0, elapsed = 0;
    unsigned tlbi = 0, fences = 0;
    unsigned long long last = 0;
    bool owned = true, lost = false, asidWrite = true;
    bool contextOwned(unsigned asid) { return owned && asid == 3 && !(lost && reads); }
    void contextWrite(unsigned offset, uint32_t value) {
        if (asidWrite && !writes)
            assert(offset == 0x610 && value == 3);
        else if (asidWrite)
            assert(writes == 1 && offset == 0x7f0 && value == UINT32_MAX);
        else
            assert(offset == 0x7f0 && value == UINT32_MAX);
        writes++;
    }
    uint32_t contextRead(unsigned offset) {
        assert(offset == 0x7f4 && writes == (asidWrite ? 2u : 1u));
        if (busy == UINT32_MAX)
            return UINT32_MAX;
        return reads++ < busy;
    }
    bool waitUs(unsigned n) {
        elapsed += n;
        return true;
    }
    void tlbInvalidateLeaf(uint64_t v) {
        ++tlbi;
        last = v;
    }
    void contextFence() { ++fences; }
};
int main() {
    Fake f;
    assert(!hesufs::syncAsid(f, 256) && !hesufs::syncAsid(f, 2) && !f.writes);
    f.busy = 25;
    assert(hesufs::syncAsid(f, 3) && f.elapsed == 3);
    f = {};
    f.lost = true;
    assert(!hesufs::syncAsid(f, 3));
    f = {};
    f.busy = 1000;
    assert(!hesufs::syncAsid(f, 3) && f.elapsed == 1023 && f.reads == 110);
    f = {};
    f.busy = UINT32_MAX;
    assert(!hesufs::syncAsid(f, 3) && !f.elapsed);

    // Leaf-only invalidation: two pages, leaf order, ASID in the top word.
    f = {};
    f.asidWrite = false;
    hesufs::TlbRange one{0x234000000ull, 8192};
    assert(hesufs::syncAsidPages(f, 3, &one, 1) && f.tlbi == 2 && f.fences == 1);
    assert(f.writes == 1 && f.reads == 1);
    const uint64_t mask = (1ull << 44) - 1;
    assert(f.last == ((((0x234000000ull + 4096) >> 12) & mask) | (3ull << 48)));

    // Two ranges from a joined removal are both invalidated before one TLBSYNC.
    f = {};
    f.asidWrite = false;
    hesufs::TlbRange two[2] = {{0x234000000ull, 4096}, {0x240000000ull, 8192}};
    assert(hesufs::syncAsidPages(f, 3, two, 2) && f.tlbi == 3 && f.fences == 1);
    assert(f.last == ((((0x240000000ull + 4096) >> 12) & mask) | (3ull << 48)));

    // More than 512 pages (or a malformed range) falls back to TLBIASID.
    f = {};
    hesufs::TlbRange big{0x234000000ull, 513 * 4096};
    assert(hesufs::syncAsidPages(f, 3, &big, 1) && f.tlbi == 0 && f.writes == 2);
    f = {};
    hesufs::TlbRange bad{0x234000001ull, 4096};
    assert(hesufs::syncAsidPages(f, 3, &bad, 1) && f.tlbi == 0 && f.writes == 2);
    f = {};
    assert(!hesufs::syncAsidPages(f, 3, nullptr, 0) && !f.writes);
    f = {};
    f.lost = true;
    f.asidWrite = false;
    assert(!hesufs::syncAsidPages(f, 3, &one, 1) && f.tlbi == 2 && f.writes == 1);
}
