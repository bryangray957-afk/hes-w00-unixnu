/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#include "HesHonorWcnPower.h"
#include "HesQcomRpmh.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static uint8_t db[4096];
static unsigned entries;
static void u16(unsigned off, uint16_t v) { db[off] = (uint8_t)v; db[off+1] = (uint8_t)(v>>8); }
static void u32(unsigned off, uint32_t v) { u16(off, (uint16_t)v); u16(off+2, (uint16_t)(v>>16)); }
static void add(const char *name, uint32_t address)
{
    assert(strlen(name) <= 8 && entries < 32);
    const unsigned at = 144 + 24 * entries++;
    memcpy(db + at, name, strlen(name)); u32(at+16, address); u16(14, (uint16_t)entries);
}
static void reset_db(void)
{
    memset(db, 0, sizeof(db)); entries = 0;
    u32(0, 1); u32(4, HES_CMD_DB_MAGIC); u16(8, 4);
}
static const char *const shared[] = {"L2G_E0", "L3G_E0", "S1J_E1", "S7G_E0", "S2J_E1", "S7F_E0", "S8F_E0"};
static const char *const aliases[] = {"ldog2", "ldog3", "smpj1", "smpg7", "smpj2", "smpf7", "smpf8"};
static void shared_db(bool alias)
{
    reset_db();
    for (unsigned i = 0; i < 7; ++i) add(alias ? aliases[i] : shared[i], 0x40000 + i * 0x100);
    add("QPC0", 0x30000); add("vrm.wcal", 0x48000); add(alias ? "rfclka1" : "C1A_E0", 0x50000);
}

struct gpio { uint8_t regs[256], order[6]; unsigned ops, writes, fail, corrupt; uint32_t owner; };
static int channel(void *ctx, uint32_t *owner)
{ struct gpio *p = ctx; if (++p->ops == p->fail) return -1; *owner = p->owner; return 0; }
static int read_reg(void *ctx, uint8_t reg, uint8_t *v)
{
    struct gpio *p = ctx; if (++p->ops == p->fail) return -1;
    *v = p->regs[reg];
    if (p->corrupt && p->writes == p->corrupt) *v ^= reg == 0x46 ? 0x80 : 1;
    return 0;
}
static int write_reg(void *ctx, uint8_t reg, uint8_t v)
{
    struct gpio *p = ctx; assert(p->writes < 6);
    if (++p->ops == p->fail) return -1;
    assert(reg == 0x42 || reg == 0x41 || reg == 0x45 || reg == 0x44 || reg == 0x40 || reg == 0x46);
    p->order[p->writes++] = reg; p->regs[reg] = v; return 0;
}
static void reset_gpio(struct gpio *p)
{ memset(p, 0, sizeof(*p)); p->regs[4] = 0x10; p->regs[5] = 0x13; }

int main(void)
{
    struct hes_honor_wcn_power_plan plan, sentinel; memset(&sentinel, 0xa5, sizeof(sentinel));
    const uint32_t volts[] = {1800, 1200, 1000, 960, 1012, 1352, 1960};
    for (unsigned alias = 0; alias < 2; ++alias) {
        shared_db(alias != 0);
        assert(hes_honor_wcn_power_plan(db, sizeof(db), HES_HONOR_WCN_SHARED, &plan));
        assert(plan.count == 10);
        for (unsigned i = 0; i < 7; ++i) {
            assert(plan.votes[i].count == 3 && plan.votes[i].wait_ms == 5);
            assert(plan.votes[i].addresses[0] == 0x40008 + i * 0x100);
            assert(plan.votes[i].addresses[1] == plan.votes[i].addresses[0] - 8);
            assert(plan.votes[i].addresses[2] == plan.votes[i].addresses[0] - 4);
            assert(plan.votes[i].values[0] == 7 && plan.votes[i].values[1] == volts[i] && plan.votes[i].values[2] == 1);
        }
        assert(plan.votes[7].addresses[0] == 0x30000 && plan.votes[7].values[0] == 0x61000400);
        assert(plan.votes[8].addresses[0] == 0x48004 && plan.votes[9].addresses[0] == 0x50004);
    }
    for (unsigned missing = 0; missing < 10; ++missing) {
        shared_db(false); db[144+24*missing] = '!'; plan = sentinel;
        assert(!hes_honor_wcn_power_plan(db, sizeof(db), HES_HONOR_WCN_SHARED, &plan));
        assert(!memcmp(&plan, &sentinel, sizeof(plan)));
    }
    shared_db(false); add("ldog2", 0x40000);
    assert(hes_honor_wcn_power_plan(db, sizeof(db), HES_HONOR_WCN_SHARED, &plan));
    u32(144+24*10+16, 0x47000); plan = sentinel;
    assert(!hes_honor_wcn_power_plan(db, sizeof(db), HES_HONOR_WCN_SHARED, &plan));
    assert(!memcmp(&plan, &sentinel, sizeof(plan)));
    for (unsigned bad = 0; bad < 4; ++bad) {
        shared_db(false);
        const uint32_t malformed[] = {0x40001, UINT32_MAX, 0x30000, 0x40100};
        u32(144+16, malformed[bad]); plan = sentinel;
        assert(!hes_honor_wcn_power_plan(db, sizeof(db), HES_HONOR_WCN_SHARED, &plan));
        assert(!memcmp(&plan, &sentinel, sizeof(plan)));
    }
    reset_db(); add("L3I_E0", 0x41000); add("L1D_E0", 0x41100);
    assert(hes_honor_wcn_power_plan(db, sizeof(db), HES_HONOR_WCN_PCIE_PHY, &plan));
    assert(plan.count == 2 && plan.votes[0].values[1] == 880 && plan.votes[1].values[1] == 1200);
    assert(plan.votes[0].values[0] == 5 && plan.votes[0].wait_ms == 2);
    plan = sentinel;
    assert(!hes_honor_wcn_power_plan(db, sizeof(db), (enum hes_honor_wcn_supplies)9, &plan));
    assert(!memcmp(&plan, &sentinel, sizeof(plan)));
    assert(!hes_honor_wcn_power_plan(0, 0, HES_HONOR_WCN_SHARED, &plan));

    struct gpio p; struct hes_honor_bt_reset_io io = {&p, channel, read_reg, write_reg};
    for (unsigned high = 0; high < 2; ++high) {
        reset_gpio(&p); assert(!hes_honor_wcn_bt_set_reset(&io, high != 0));
        assert(p.writes == 6 && p.ops == 15 && p.regs[0x44] == (high ? 0x80 : 0));
        assert(p.order[3] == 0x44 && p.order[4] == 0x40 && p.order[5] == 0x46);
    }
    for (unsigned fail = 1; fail <= 15; ++fail) {
        reset_gpio(&p); p.fail = fail; assert(hes_honor_wcn_bt_set_reset(&io, true));
        assert(p.ops == fail);
    }
    for (unsigned corrupt = 1; corrupt <= 6; ++corrupt) {
        reset_gpio(&p); p.corrupt = corrupt;
        assert(hes_honor_wcn_bt_set_reset(&io, true) && p.writes == corrupt);
    }
    reset_gpio(&p); p.owner = 1; assert(hes_honor_wcn_bt_set_reset(&io, true) && !p.writes);
    reset_gpio(&p); p.regs[4] = 0x11; assert(hes_honor_wcn_bt_set_reset(&io, true) && !p.writes);
    reset_gpio(&p); p.regs[5] = 0xff; assert(hes_honor_wcn_bt_set_reset(&io, true) && !p.writes);
    puts("Honor WCN: complete power plans, aliases, atomic rejection and bounded BT GPIO sequence passed.");
}
