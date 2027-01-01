/* SPDX-License-Identifier: BSD-2-Clause-Patent */
/* Copyright (c) 2026, UniXNU contributors. All rights reserved.
 * Supply values adapted from the pinned Honor composition of HesWcn.cpp.
 * See third_party/honor-win-pad/LICENSE and analysis/HONOR_WCN_POWER_20270102.md. */
#include "HesHonorWcnPower.h"
#include "../HesTouch/HesQcomRpmh.h"

struct rail { const char *name, *alias; uint32_t mv; };
/* Pinned same-model Honor daily power composition, derived from its stock DT. */
static const struct rail shared[] = {
    {"L2G_E0", "ldog2", 1800}, {"L3G_E0", "ldog3", 1200},
    {"S1J_E1", "smpj1", 1000}, {"S7G_E0", "smpg7", 960},
    {"S2J_E1", "smpj2", 1012}, {"S7F_E0", "smpf7", 1352},
    {"S8F_E0", "smpf8", 1960}
};
static const struct rail phy[] = {
    {"L3I_E0", "ldoi3", 880}, {"L1D_E0", "ldod1", 1200}
};

static bool resource(const uint8_t *db, size_t bytes, const char *name,
                     const char *alias, uint32_t *address)
{
    struct hes_rpmh_resource first = {0}, second = {0};
    const int a = hes_rpmh_cmd_db_find(db, bytes, name, &first);
    const int b = alias ? hes_rpmh_cmd_db_find(db, bytes, alias, &second) : HES_RPMH_MISSING;
    if ((a != HES_RPMH_OK && a != HES_RPMH_MISSING) ||
        (b != HES_RPMH_OK && b != HES_RPMH_MISSING) ||
        (a != HES_RPMH_OK && b != HES_RPMH_OK) ||
        (a == HES_RPMH_OK && b == HES_RPMH_OK && first.address != second.address)) return false;
    const uint32_t value = a == HES_RPMH_OK ? first.address : second.address;
    if (!value || (value & 3U) || value > UINT32_MAX - 8U) return false;
    *address = value;
    return true;
}

bool hes_honor_wcn_power_plan(const uint8_t *db, size_t bytes,
    enum hes_honor_wcn_supplies kind, struct hes_honor_wcn_power_plan *out)
{
    if (!db || !out || (kind != HES_HONOR_WCN_SHARED && kind != HES_HONOR_WCN_PCIE_PHY)) return false;
    struct hes_honor_wcn_power_plan plan = {0};
    const struct rail *rails = kind == HES_HONOR_WCN_SHARED ? shared : phy;
    const unsigned count = kind == HES_HONOR_WCN_SHARED ? 7U : 2U;
    for (unsigned i = 0; i < count; ++i) {
        uint32_t address;
        if (!resource(db, bytes, rails[i].name, rails[i].alias, &address) ||
            HES_RPMH_SLAVE(address) != HES_RPMH_SLAVE_VRM) return false;
        struct hes_honor_wcn_vote *vote = &plan.votes[plan.count++];
        *vote = (struct hes_honor_wcn_vote){
            {address + 8U, address, address + 4U},
            {kind == HES_HONOR_WCN_SHARED ? 7U : 5U, rails[i].mv, 1U},
            3U, kind == HES_HONOR_WCN_SHARED ? 5U : 2U
        };
    }
    if (kind == HES_HONOR_WCN_SHARED) {
        uint32_t qpc, wcal, rf;
        /* These are required for a complete plan, never guessed or silently skipped. */
        if (!resource(db, bytes, "QPC0", 0, &qpc) ||
            !resource(db, bytes, "vrm.wcal", 0, &wcal) ||
            !resource(db, bytes, "C1A_E0", "rfclka1", &rf)) return false;
        plan.votes[plan.count++] = (struct hes_honor_wcn_vote){
            {qpc, 0, 0}, {(1U << 30) | (1U << 29) | (0x400U << 14) | 0x400U, 0, 0}, 1, 0};
        plan.votes[plan.count++] = (struct hes_honor_wcn_vote){{wcal + 4U, 0, 0}, {1, 0, 0}, 1, 0};
        plan.votes[plan.count++] = (struct hes_honor_wcn_vote){{rf + 4U, 0, 0}, {1, 0, 0}, 1, 0};
    }
    for (unsigned i = 0; i < plan.count; ++i)
        for (unsigned j = 0; j < plan.votes[i].count; ++j)
            for (unsigned k = 0; k <= i; ++k)
                for (unsigned n = 0; n < (k == i ? j : plan.votes[k].count); ++n)
                    if (plan.votes[i].addresses[j] == plan.votes[k].addresses[n]) return false;
    *out = plan;
    return true;
}

int hes_honor_wcn_bt_set_reset(const struct hes_honor_bt_reset_io *io, bool high)
{
    if (!io || !io->channel_owner || !io->read || !io->write) return -1;
    uint32_t owner = UINT32_MAX;
    uint8_t type, subtype;
    if (io->channel_owner(io->ctx, &owner) || owner ||
        io->read(io->ctx, 4, &type) || type != 0x10 ||
        io->read(io->ctx, 5, &subtype) || !subtype || subtype == 0xff) return -2;
    /* The production SPMI writer additionally verifies observer/RW identity.
     * Load the desired output before selecting output mode and enabling it. */
    const struct { uint8_t reg, value, mask; } setup[] = {
        {0x42, 5, 7}, {0x41, 1, 7}, {0x45, 3, 0x83},
        {0x44, high ? 0x80 : 0, 0x8f}, {0x40, 1, 7}, {0x46, 0x80, 0x80}
    };
    for (unsigned i = 0; i < sizeof(setup) / sizeof(setup[0]); ++i) {
        uint8_t value;
        if (io->write(io->ctx, setup[i].reg, setup[i].value) ||
            io->read(io->ctx, setup[i].reg, &value) ||
            (value & setup[i].mask) != setup[i].value) return -3;
    }
    return 0;
}
