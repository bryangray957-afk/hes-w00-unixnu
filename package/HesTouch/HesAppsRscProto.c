/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#include "HesAppsRscProto.h"

#define TCS UINT32_C(0xd00)
#define ACTIVE (UINT32_C(1) << 16)
#define TRIGGER (UINT32_C(1) << 24)

static bool read_reg(const struct hes_apps_rsc_io *io, uint32_t offset, uint32_t *v)
{
    return io->read(io->ctx, offset, v) && *v != UINT32_MAX;
}

static bool irq_restore(struct hes_apps_rsc_owner *owner, const struct hes_apps_rsc_io *io)
{
    uint32_t current, check;
    if (!owner->added_irq) return true;
    if (!read_reg(io, TCS, &current)) return false;
    /* Restore only our own bit; other TCS owners can change theirs. */
    if ((current & 1U) && (!io->write(io->ctx, TCS, current & ~1U) ||
        !read_reg(io, TCS, &check) || (check & 1U))) return false;
    owner->added_irq = false;
    return true;
}

static bool fingerprint(const struct hes_apps_rsc_owner *owner,
                        const struct hes_apps_rsc_io *io, const struct hes_rsc_layout *l)
{
    uint32_t v;
    const uint32_t mask = (1U << owner->count) - 1U;
    if (!read_reg(io, TCS + l->cmd_enable, &v) || v != mask ||
        !read_reg(io, TCS + l->wait_for_cmpl, &v) || v != mask ||
        !read_reg(io, TCS + l->control, &v) || !(v & ACTIVE) ||
        (v & ~(ACTIVE | TRIGGER))) return false;
    for (unsigned i = 0; i < owner->count; ++i) {
        const uint32_t off = TCS + i * l->cmd_stride;
        if (!read_reg(io, off + l->cmd_msgid, &v) || v != owner->msgids[i] ||
            !read_reg(io, off + l->cmd_addr, &v) || v != owner->addresses[i] ||
            !read_reg(io, off + l->cmd_data, &v) || v != owner->values[i]) return false;
    }
    return true;
}

static enum hes_apps_rsc_result finish(struct hes_apps_rsc_owner *owner,
    const struct hes_apps_rsc_io *io, const struct hes_rsc_layout *l)
{
    uint32_t irq, status, v;
    for (unsigned poll = 0; poll < 1000; ++poll) {
        if (!read_reg(io, TCS + l->irq_status, &irq) ||
            !read_reg(io, TCS + l->status, &status)) return HES_APPS_RSC_IO;
        if ((irq & 1U) && (status & 1U)) {
            if (!fingerprint(owner, io, l)) return HES_APPS_RSC_LOST;
            bool response = true;
            for (unsigned i = 0; i < owner->count; ++i) {
                if (!read_reg(io, TCS + l->cmd_status + i * l->cmd_stride, &v))
                    return HES_APPS_RSC_IO;
                if ((v & HES_RPMH_CMD_DONE) != HES_RPMH_CMD_DONE) response = false;
            }
            /* Idle plus our completion establishes that this exact request
             * may be retired, even when a command has a bad response. */
            if (!io->write(io->ctx, TCS + l->control, 0) ||
                !io->write(io->ctx, TCS + l->cmd_enable, 0) ||
                !io->write(io->ctx, TCS + l->wait_for_cmpl, 0) ||
                !io->write(io->ctx, TCS + l->irq_clear, 1) ||
                !read_reg(io, TCS + l->control, &v) || v ||
                !read_reg(io, TCS + l->cmd_enable, &v) || v ||
                !read_reg(io, TCS + l->wait_for_cmpl, &v) || v ||
                !read_reg(io, TCS + l->irq_status, &v) || (v & 1U) ||
                !irq_restore(owner, io)) return HES_APPS_RSC_IO;
            owner->pending = false;
            owner->count = 0;
            return response ? HES_APPS_RSC_OK : HES_APPS_RSC_RESPONSE;
        }
        io->delay(io->ctx);
    }
    return HES_APPS_RSC_TIMEOUT;
}

enum hes_apps_rsc_result hes_apps_rsc_transaction(struct hes_apps_rsc_owner *owner,
    const struct hes_apps_rsc_io *io, const uint32_t *addresses,
    const uint32_t *values, unsigned count)
{
    if (!owner || !io || !io->read || !io->write || !io->delay || !addresses ||
        !values || !count || count > HES_RPMH_MAX_COMMANDS) return HES_APPS_RSC_ARGUMENT;
    for (unsigned i = 0; i < count; ++i) {
        if (!addresses[i] || (addresses[i] & 3U) || values[i] == UINT32_MAX)
            return HES_APPS_RSC_ARGUMENT;
        for (unsigned j = 0; j < i; ++j)
            if (addresses[i] == addresses[j]) return HES_APPS_RSC_ARGUMENT;
    }
    uint32_t id, status, enabled, irq, control, irq_enable, check;
    if (!read_reg(io, 0, &id)) return HES_APPS_RSC_IO;
    if (owner->pending && owner->drv_id != id) return HES_APPS_RSC_LOST;
    const unsigned major = (id >> 16) & 255U;
    if (major < 2 || major > 4) return HES_APPS_RSC_ARGUMENT;
    const struct hes_rsc_layout layout = hes_rpmh_rsc_layout(id);
    const struct hes_rsc_layout *l = &layout;
    if (owner->pending) {
        if (owner->drv_id != id || !owner->count || owner->count > HES_RPMH_MAX_COMMANDS ||
            !fingerprint(owner, io, l)) return HES_APPS_RSC_LOST;
        const enum hes_apps_rsc_result prior = finish(owner, io, l);
        if (prior != HES_APPS_RSC_OK) {
            if (prior == HES_APPS_RSC_TIMEOUT) {
                if (!fingerprint(owner, io, l)) return HES_APPS_RSC_LOST;
                if (!irq_restore(owner, io)) return HES_APPS_RSC_IO;
            }
            return prior;
        }
        /* A late completion retires the previous request; it is never the
         * acknowledgement of the new request below. */
    }
    if (!read_reg(io, TCS + l->status, &status) ||
        !read_reg(io, TCS + l->cmd_enable, &enabled) ||
        !read_reg(io, TCS + l->irq_status, &irq) ||
        !read_reg(io, TCS + l->control, &control) ||
        !read_reg(io, TCS, &irq_enable)) return HES_APPS_RSC_IO;
    if (!(status & 1U) || enabled || (irq & 1U) || control) return HES_APPS_RSC_BUSY;

    struct hes_rpmh_write writes[HES_RPMH_MAX_WRITES];
    const unsigned n = hes_rpmh_active_request(l, 0, addresses, values, count,
                                               writes, HES_RPMH_MAX_WRITES);
    if (!n) return HES_APPS_RSC_ARGUMENT;
    owner->drv_id = id;
    owner->count = count;
    for (unsigned i = 0; i < count; ++i) {
        owner->addresses[i] = addresses[i];
        owner->values[i] = values[i];
        owner->msgids[i] = writes[2 + 3 * i].value;
    }
    owner->added_irq = !(irq_enable & 1U);
    /* Publish uncertainty before the first write. An incomplete setup or
     * failed cleanup stays owned and cannot be silently reused. */
    owner->pending = true;
    if (!io->write(io->ctx, TCS, irq_enable | 1U) ||
        !read_reg(io, TCS, &check) || !(check & 1U)) {
        return HES_APPS_RSC_IO;
    }
    for (unsigned i = 0; i < n; ++i) {
        if (!io->write(io->ctx, TCS + writes[i].offset, writes[i].value)) {
            return HES_APPS_RSC_IO;
        }
    }
    const enum hes_apps_rsc_result result = finish(owner, io, l);
    if (result == HES_APPS_RSC_TIMEOUT) {
        if (!fingerprint(owner, io, l)) return HES_APPS_RSC_LOST;
        if (!irq_restore(owner, io)) return HES_APPS_RSC_IO;
    }
    return result;
}
