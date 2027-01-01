/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#include "HesAppsRscProto.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

#define TCS 0xd00U
struct device {
    uint32_t regs[0x4000];
    struct hes_rsc_layout layout;
    unsigned reads, writes, delays, kicks, complete_after, remaining, fail_at, access;
    unsigned takeover_after;
    bool running, never, bad_response, other_irq;
};
static struct device d;
static struct hes_apps_rsc_owner owner;
static const uint32_t addresses[] = {0x40000, 0x40008, 0x40004, 0x40100};
static const uint32_t values[] = {1800, 7, 1, 1};

static bool read_reg(void *ctx, uint32_t off, uint32_t *value)
{
    struct device *p = ctx;
    assert(!(off & 3) && off < sizeof(p->regs));
    ++p->reads;
    if (++p->access == p->fail_at) return false;
    *value = p->regs[off / 4]; return true;
}

static bool write_reg(void *ctx, uint32_t off, uint32_t value)
{
    struct device *p = ctx;
    const struct hes_rsc_layout *l = &p->layout;
    assert(!(off & 3) && off >= TCS && off < TCS + 0x100);
    ++p->writes;
    if (++p->access == p->fail_at) return false;
    if (off == TCS + l->irq_clear) { p->regs[(TCS + l->irq_status) / 4] &= ~value; return true; }
    p->regs[off / 4] = value;
    if (off == TCS + l->control && (value & (1U << 24))) {
        assert(!p->running);
        ++p->kicks; p->running = true; p->remaining = p->complete_after;
        p->regs[(TCS + l->status) / 4] = 0;
        p->regs[(TCS + l->irq_status) / 4] &= ~1U;
        for (unsigned i = 0; i < HES_RPMH_MAX_COMMANDS; ++i)
            p->regs[(TCS + l->cmd_status + i * l->cmd_stride) / 4] = 0;
    }
    return true;
}

static void complete(void)
{
    const struct hes_rsc_layout *l = &d.layout;
    d.running = false; d.never = false;
    d.regs[(TCS + l->status) / 4] = 1;
    d.regs[(TCS + l->irq_status) / 4] |= 1;
    for (unsigned i = 0; i < HES_RPMH_MAX_COMMANDS; ++i)
        d.regs[(TCS + l->cmd_status + i * l->cmd_stride) / 4] =
            d.bad_response && i == 1 ? 0x100 : HES_RPMH_CMD_DONE;
}

static void delay(void *ctx)
{
    struct device *p = ctx; ++p->delays;
    if (p->other_irq) p->regs[TCS / 4] |= 8;
    if (p->takeover_after && p->delays == p->takeover_after)
        p->regs[(TCS + p->layout.cmd_addr) / 4] ^= 4;
    if (p->running && !p->never && p->remaining && --p->remaining == 0) complete();
}
static const struct hes_apps_rsc_io io = {&d, read_reg, write_reg, delay};
static void reset(unsigned major)
{
    memset(&d, 0, sizeof(d)); memset(&owner, 0, sizeof(owner));
    d.regs[0] = major << 16; d.layout = hes_rpmh_rsc_layout(d.regs[0]);
    d.regs[(TCS + d.layout.status) / 4] = 1;
    d.regs[TCS / 4] = 4; d.complete_after = 2;
}
static enum hes_apps_rsc_result vote(unsigned n)
{ return hes_apps_rsc_transaction(&owner, &io, addresses, values, n); }

int main(void)
{
    for (unsigned major = 2; major <= 4; ++major) {
        for (unsigned n = 1; n <= 4; ++n) {
            reset(major); d.other_irq = true;
            assert(vote(n) == HES_APPS_RSC_OK && d.kicks == 1);
            assert(!owner.pending && !owner.count && !owner.added_irq);
            assert(!d.running && d.regs[TCS / 4] == 12);
            assert(vote(n) == HES_APPS_RSC_OK && d.kicks == 2);
        }
    }
    reset(4); d.regs[TCS / 4] |= 1;
    assert(vote(3) == HES_APPS_RSC_OK && d.regs[TCS / 4] == 5);
    for (unsigned which = 0; which < 4; ++which) {
        reset(4);
        const unsigned offsets[] = {d.layout.status, d.layout.cmd_enable,
                                    d.layout.irq_status, d.layout.control};
        d.regs[(TCS + offsets[which]) / 4] = which == 0 ? 0 : 1;
        assert(vote(3) == HES_APPS_RSC_BUSY && !d.writes && !owner.pending);
    }
    reset(4); assert(vote(0) == HES_APPS_RSC_ARGUMENT);
    assert(vote(5) == HES_APPS_RSC_ARGUMENT && !d.reads && !d.writes);
    const uint32_t duplicate[] = {0x40000, 0x40000};
    assert(hes_apps_rsc_transaction(&owner, &io, duplicate, values, 2) == HES_APPS_RSC_ARGUMENT);
    const uint32_t bad[] = {0, 1, UINT32_MAX};
    for (unsigned i = 0; i < 3; ++i)
        assert(hes_apps_rsc_transaction(&owner, &io, bad + i, values, 1) == HES_APPS_RSC_ARGUMENT);
    for (unsigned major = 0; major <= 6; ++major) {
        if (major >= 2 && major <= 4) continue;
        reset(major); assert(vote(3) == HES_APPS_RSC_ARGUMENT && !d.writes);
    }
    reset(4); d.regs[0] = UINT32_MAX;
    assert(vote(3) == HES_APPS_RSC_IO && !d.writes);

    // Timeout retains the exact request, refuses to overwrite it, and never
    // mistakes its late completion for an acknowledgement of the next one.
    reset(4); d.never = true;
    assert(vote(3) == HES_APPS_RSC_TIMEOUT && owner.pending && d.kicks == 1);
    assert(d.delays == 1000 && d.running && d.regs[TCS / 4] == 4);
    assert(vote(3) == HES_APPS_RSC_TIMEOUT && d.kicks == 1 && owner.pending);
    complete(); d.never = true;
    assert(vote(3) == HES_APPS_RSC_TIMEOUT && d.kicks == 2 && owner.pending);
    complete();
    assert(vote(3) == HES_APPS_RSC_OK && d.kicks == 3 && !owner.pending);

    // A changed command or driver identity is not ours to acknowledge.
    for (unsigned changed = 0; changed < 6; ++changed) {
        reset(4); d.never = true; assert(vote(3) == HES_APPS_RSC_TIMEOUT);
        complete();
        const unsigned offsets[] = {0, TCS + d.layout.cmd_addr, TCS + d.layout.cmd_data,
            TCS + d.layout.cmd_msgid, TCS + d.layout.cmd_enable, TCS + d.layout.wait_for_cmpl};
        d.regs[offsets[changed] / 4] ^= changed == 0 ? 1U << 16 : 4U;
        const unsigned before = d.writes;
        assert(vote(3) == HES_APPS_RSC_LOST && owner.pending && d.writes == before);
    }
    reset(4); d.never = true; d.takeover_after = 1;
    assert(vote(3) == HES_APPS_RSC_LOST && owner.pending);
    const unsigned before = d.writes;
    assert(vote(3) == HES_APPS_RSC_LOST && d.writes == before);

    reset(4); d.bad_response = true;
    assert(vote(3) == HES_APPS_RSC_RESPONSE && !owner.pending && !d.running);
    d.bad_response = false; assert(vote(3) == HES_APPS_RSC_OK);

    // Fail every individual I/O of one successful transaction. Every failure
    // is rejected, with uncertain setup/completion retained for a later call.
    reset(4); assert(vote(3) == HES_APPS_RSC_OK);
    const unsigned accesses = d.access;
    for (unsigned failure = 1; failure <= accesses; ++failure) {
        reset(4); d.fail_at = failure;
        assert(vote(3) != HES_APPS_RSC_OK);
        assert(d.kicks <= 1);
    }
    printf("Apps RSC: layouts, busy/invalid, timeouts, late completions, lost ownership, IRQ bits and %u injected I/O failures passed.\n", accesses);
}
