// SPDX-License-Identifier: BSD-2-Clause-Patent
// UniXNU-baldur R175t. The AOP table can start at an unaligned address.
// Drop trailing padding only. Index zero remains the off vote.
static unsigned hes_arc_count(const struct icd_resource *r) {
    if (!r->aux || (r->aux_bytes & 1u)) return 0;
    unsigned n = r->aux_bytes / 2;
    while (n && !u16(r->aux + (n - 1) * 2)) --n;
    return n <= 256 ? n : 0;
}

static int arc_votes(const struct icd_resource *pri, const struct icd_resource *sec,
                     const struct ihf_level *levels, unsigned n, uint32_t *votes, int *failed) {
    const unsigned pn = hes_arc_count(pri), sn = hes_arc_count(sec);
    if (!pn || !sn) return -1;
    for (unsigned i = 0; i < n; ++i) {
        const unsigned request = levels[i].level;
        unsigned p = 0, s = 0;
        while (p < pn && u16(pri->aux + 2 * p) < request) ++p;
        if (p == pn) { *failed = (int)request; return -2; }
        // The firmware may round up. Vote for the actual primary corner
        // on GMXC/MX, saturating at its highest populated index.
        const uint32_t physical = u16(pri->aux + 2 * p);
        while (s + 1 < sn && u16(sec->aux + 2 * s) < physical) ++s;
        votes[i] = (physical << 16) | (s << 8) | p;
    }
    return 0;
}
