/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#include "HesWcn7850SmmuPlan.h"

#define VALID (UINT32_C(1) << 31)
struct geometry { uint32_t streams, banks, first, pages; };
static bool geometry(uint32_t cr0, uint32_t id0, uint32_t id1, uint32_t id2,
                     struct geometry *g)
{
    if ((cr0 & 9U) || (id0 & 0x48000000U) != 0x48000000U ||
        (id1 & VALID) || !(id2 & 0x1000U) || ((id2 >> 4) & 15U) < 2)
        return false;
    for (unsigned shift = 0; shift <= 8; shift += 4)
        if (((id2 >> shift) & 15U) > 5) return false;
    *g = (struct geometry){id0 & 255U, id1 & 255U, (id1 >> 16) & 255U,
                          2U << ((id1 >> 28) & 7U)};
    return g->streams >= 2 && g->streams <= HES_WCN_SMMU_MAX &&
        g->banks >= 3 && g->banks <= HES_WCN_SMMU_MAX && g->banks <= g->pages &&
        g->first < g->banks - 2 && (g->pages + g->banks) * 4096U <= HES_WCN_SMMU_SIZE;
}
static bool read_word(const struct hes_wcn_pcie_io *io, uint32_t off, uint32_t *v)
{
    return off <= HES_WCN_SMMU_SIZE - 4 && !(off & 3U) &&
        io->read(io->ctx, HES_WCN_SMMU_BASE + off, v) && *v != UINT32_MAX;
}
bool hes_wcn_smmu_census_read(const struct hes_wcn_pcie_io *io,
                             struct hes_wcn_smmu_census *c)
{
    if (!c) return false;
    c->id0 = 0;
    if (!io || !io->read) return false;
    uint32_t cr0, id0, id1, id2; struct geometry g;
    if (!read_word(io, 0, &cr0) || !read_word(io, 0x20, &id0) ||
        !read_word(io, 0x24, &id1) || !read_word(io, 0x28, &id2) ||
        !geometry(cr0, id0, id1, id2, &g)) return false;
    for (uint32_t i = 0; i < g.streams; ++i) {
        if (!read_word(io, 0x800 + 4 * i, &c->smr[i])) return false;
        c->s2cr[i] = 0;
        if ((c->smr[i] & VALID) && !read_word(io, 0xc00 + 4 * i, &c->s2cr[i]))
            return false;
    }
    for (uint32_t b = 0; b < g.banks; ++b) {
        const uint32_t cb = (g.pages + b) * 4096U;
        if (!read_word(io, cb, &c->sctlr[b])) return false;
        c->cbar[b] = c->cba2r[b] = c->tcr[b] = 0;
        c->ttbr0_hi[b] = c->ttbr1_hi[b] = c->contextidr[b] = 0;
        if (!(c->sctlr[b] & 1U)) continue;
        if (!read_word(io, 0x1000 + 4 * b, &c->cbar[b])) return false;
        if (!((c->cbar[b] >> 16) & 3U)) continue; /* Stage 2 only: no ASID. */
        if (!read_word(io, 0x1800 + 4 * b, &c->cba2r[b])) return false;
        if (!(c->cba2r[b] & 1U) && !read_word(io, cb + 0x30, &c->tcr[b])) return false;
        if ((c->cba2r[b] & 1U) || (c->tcr[b] & VALID)) {
            if (!read_word(io, cb + 0x24, &c->ttbr0_hi[b]) ||
                !read_word(io, cb + 0x2c, &c->ttbr1_hi[b])) return false;
        } else if (!read_word(io, cb + 0x34, &c->contextidr[b])) return false;
    }
    c->cr0 = cr0; c->id1 = id1; c->id2 = id2; c->id0 = id0;
    return true;
}
static void mark(uint64_t *bits, uint32_t n) { bits[n / 64] |= UINT64_C(1) << (n % 64); }
static bool marked(const uint64_t *bits, uint32_t n) { return (bits[n / 64] >> (n % 64)) & 1U; }

enum hes_wcn_smmu_choice hes_wcn_smmu_choose(const struct hes_wcn_smmu_census *c,
    const struct hes_wcn_smmu_exclusions *x, uint64_t ttbr0, struct hes_wcn_smmu_plan *out)
{
    if (!c || !x || !out || !ttbr0 || (ttbr0 & 4095U) || (ttbr0 >> 40))
        return HES_WCN_SMMU_INPUT;
    struct geometry g;
    if (!geometry(c->cr0, c->id0, c->id1, c->id2, &g)) return HES_WCN_SMMU_GEOMETRY;
    struct hes_wcn_smmu_plan p = {0};
    struct hes_wcn_reservation *r = &p.reservation;
    r->ncb = g.banks; r->rc_sid = HES_WCN_RC_SID; r->ep_sid = HES_WCN_EP_SID;
    for (unsigned i = 0; i < 2; ++i) {
        r->reserved[i] = x->reserved[i]; r->shared[i] = x->shared[i];
        p.stream[i] = g.streams;
    }
    for (unsigned i = 0; i < 4; ++i) r->used_asids[i] = x->used_asids[i];
    mark(r->used_asids, 0); mark(r->used_asids, 1); mark(r->used_asids, 2);
    mark(r->used_asids, 0xa3);
    mark(r->reserved, g.banks - 2); mark(r->reserved, g.banks - 1);
    for (uint32_t b = 0; b < g.banks; ++b) {
        if (c->sctlr[b] == UINT32_MAX) return HES_WCN_SMMU_AMBIGUOUS;
        if (b < g.first) mark(r->reserved, b);
        if (c->sctlr[b] & 1U) {
            mark(r->reserved, b);
            if (c->cbar[b] == UINT32_MAX) return HES_WCN_SMMU_AMBIGUOUS;
            if (!((c->cbar[b] >> 16) & 3U)) continue;
            if (c->cba2r[b] == UINT32_MAX || (!(c->cba2r[b] & 1U) && c->tcr[b] == UINT32_MAX))
                return HES_WCN_SMMU_AMBIGUOUS;
            /* Over-reserve the low byte even on a 16-bit-ASID bank. This
             * owner only allocates an eight-bit ASID. */
            if ((c->cba2r[b] & 1U) || (c->tcr[b] & VALID)) {
                if (c->ttbr0_hi[b] == UINT32_MAX || c->ttbr1_hi[b] == UINT32_MAX)
                    return HES_WCN_SMMU_AMBIGUOUS;
                mark(r->used_asids, (c->ttbr0_hi[b] >> 16) & 255U);
                mark(r->used_asids, (c->ttbr1_hi[b] >> 16) & 255U);
            } else {
                if (c->contextidr[b] == UINT32_MAX) return HES_WCN_SMMU_AMBIGUOUS;
                mark(r->used_asids, c->contextidr[b] & 255U);
            }
        }
    }
    for (uint32_t i = 0; i < g.streams; ++i) {
        const uint32_t smr = c->smr[i], s2cr = c->s2cr[i];
        if (!(smr & VALID)) continue;
        const uint32_t mask = (smr >> 16) & 0x7fffU;
        const uint32_t type = (s2cr >> 16) & 3U, bank = s2cr & 255U;
        if ((smr & 0x8000U) || s2cr == UINT32_MAX || type == 3 ||
            (type == 0 && bank >= g.banks)) return HES_WCN_SMMU_AMBIGUOUS;
        unsigned matching = 2;
        for (unsigned n = 0; n < 2; ++n) {
            const uint32_t sid = n ? HES_WCN_EP_SID : HES_WCN_RC_SID;
            if (((smr ^ sid) & ~mask & 0x7fffU) != 0) continue;
            if (smr != (VALID | sid) || p.reuse[n] || marked(x->streams, i) ||
                (type == 0 && (c->sctlr[bank] & 1U))) return HES_WCN_SMMU_AMBIGUOUS;
            p.stream[n] = i; p.reuse[n] = true; matching = n;
        }
        if (matching == 2 && type == 0) mark(r->reserved, bank);
    }
    for (unsigned n = 0; n < 2; ++n) {
        if (p.reuse[n]) continue;
        for (uint32_t i = 0; i < g.streams; ++i)
            if (!(c->smr[i] & VALID) && !marked(x->streams, i) &&
                (n == 0 || i != p.stream[0])) {
                p.stream[n] = i; break;
            }
        if (p.stream[n] == g.streams) return HES_WCN_SMMU_NO_STREAM;
    }
    r->context.bank = g.banks;
    for (uint32_t b = g.first; b < g.banks - 2; ++b)
        if (!marked(r->reserved, b) && !marked(r->shared, b)) { r->context.bank = b; break; }
    if (r->context.bank == g.banks) return HES_WCN_SMMU_NO_BANK;
    for (uint32_t asid = 3; asid < 256; ++asid)
        if (!marked(r->used_asids, asid)) { r->context.asid = asid; break; }
    if (!r->context.asid) return HES_WCN_SMMU_NO_ASID;
    r->context.ttbr0 = ttbr0;
    struct hes_wcn_stage1 checked;
    if (!hes_wcn_stage_plan(r, &checked)) return HES_WCN_SMMU_INPUT;
    *out = p;
    return HES_WCN_SMMU_CHOSEN;
}
