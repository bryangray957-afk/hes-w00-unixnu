/* SPDX-License-Identifier: BSD-2-Clause-Patent */
/* Honor-composed Iceland PCIe sequence, adapted to checked physical IO.
 * See analysis/HONOR_WIFI_LINK_20270102.md for pinned provenance. */
#include "HesHonorWifiLink.h"
#include "HesWcn7850Hw.h"
#include "HesHonorWifiFirmware.h"

#define GCC HES_WCN_GCC_BASE
#define PARF HES_WCN_PARF_BASE
#define PHY HES_WCN_PHY_BASE
#define DBI HES_WCN_DM_CORE_BASE
#define ATU HES_WCN_IATU_BASE
#define CFG (DBI + 0x100000)
#define BAR HES_WCN_OBSERVED_EP_BASE
#define EXPECTED ((HES_WCN_DEVICE_ID << 16) | HES_WCN_VENDOR_ID)
#define GPIO(n) (HES_WCN_TLMM_BASE + (uint64_t)(n) * HES_WCN_TLMM_STRIDE)

bool hes_honor_wifi_qmp_valid(const uint8_t *p, size_t bytes)
{
    if (!p || bytes < 4 || bytes % 4 || bytes > 512 * 4 ||
        p[0] != 0x40 || p[1] != 0x14 || p[2] != 3 || p[3]) return false;
    for (size_t i = 0; i < bytes; i += 4) {
        const unsigned off = p[i] | ((unsigned)p[i + 1] << 8);
        if ((off & 3) || off >= HES_WCN_PHY_SIZE ||
            off == 0x1400 || off == 0x1444) return false;
    }
    return true;
}

struct run {
    const struct hes_honor_wifi_link_io *io;
    struct hes_honor_wifi_link_result *result;
};
static bool get(struct run *s, uint64_t pa, uint32_t *value)
{
    return s->io->read(s->io->ctx, pa, value) && *value != UINT32_MAX;
}
static bool put(struct run *s, uint64_t pa, uint32_t value, uint32_t mask)
{
    uint32_t check;
    /* The attempted write may have reached hardware even on callback error. */
    s->result->wrote = true;
    return s->io->write(s->io->ctx, pa, value) &&
        (!mask || (get(s, pa, &check) && !((check ^ value) & mask)));
}
static bool bits(struct run *s, uint64_t pa, uint32_t clear, uint32_t set)
{
    uint32_t value;
    return get(s, pa, &value) && put(s, pa, (value & ~clear) | set, clear | set);
}
static bool wait_bits(struct run *s, uint64_t pa, uint32_t mask, uint32_t want,
                      unsigned attempts, unsigned us)
{
    for (unsigned i = 0; i < attempts; ++i) {
        uint32_t value;
        if (!get(s, pa, &value)) return false;
        if ((value & mask) == want) return true;
        s->io->delay_us(s->io->ctx, us);
    }
    return false;
}
static bool output(struct run *s, unsigned pin, bool high, uint32_t cfg)
{
    /* Output latch before output-enable prevents a reset-release glitch. */
    return put(s, GPIO(pin) + 4, high ? 2 : 0, 2) &&
        put(s, GPIO(pin), cfg, 0x3ff);
}
static bool atu(struct run *s, unsigned off, uint64_t base, uint64_t target,
                 uint32_t bytes, uint32_t type)
{
    const uint64_t p = ATU + off;
    /* Disable before changing a window; require every programmed bound. */
    return put(s, p + 4, 0, 0x80000000) &&
        put(s, p + 8, (uint32_t)base, UINT32_MAX) &&
        put(s, p + 12, (uint32_t)(base >> 32), UINT32_MAX) &&
        put(s, p + 16, (uint32_t)(base + bytes - 1), UINT32_MAX) &&
        put(s, p + 32, (uint32_t)((base + bytes - 1) >> 32), UINT32_MAX) &&
        put(s, p + 20, (uint32_t)target, UINT32_MAX) &&
        put(s, p + 24, (uint32_t)(target >> 32), UINT32_MAX) &&
        put(s, p, type, UINT32_MAX) &&
        put(s, p + 4, 0x80000000, 0) &&
        wait_bits(s, p + 4, 0x80000000, 0x80000000, 10, 10);
}

enum stop_point { RUN_FULL, STOP_RESET_LOW, STOP_WLAN_RELEASED, STOP_CLOCKS_READY };
static bool run_link(const struct hes_honor_wifi_link_io *io,
    const uint8_t *qmp, size_t bytes, struct hes_honor_wifi_link_result *out,
    enum stop_point stop)
{
    if (!out || !io || !io->read || !io->write || !io->delay_us || !io->supplies ||
        !hes_honor_wifi_qmp_valid(qmp, bytes)) return false;
    *out = (struct hes_honor_wifi_link_result){0};
    struct run state = {io, out}, *s = &state;
    uint32_t v, d0, d1, mask, command;
    out->phase = HES_WIFI_LINK_SUPPLIES;
    /* Supply adapters quarantine their own uncertain requests. Mark the
     * attempt even when the first supply call itself returns an error. */
    out->wrote = true;
    if (io->supplies(io->ctx, 0) || io->supplies(io->ctx, 1)) return false;
    out->phase = HES_WIFI_LINK_RESET;
    if (!output(s, 102, false, (1u << 9) | 1) ||
        !output(s, 16, false, (1u << 9) | (7u << 6) | 3) ||
        !put(s, GPIO(103), (1u << 2) | 3, 0x3ff) ||
        !put(s, GPIO(104), 3, 0x3ff) ||
        !bits(s, GPIO(18), 0x3c, 1u << 2) ||
        !bits(s, GPIO(19), 0x3c, 1u << 2)) return false;
    io->delay_us(io->ctx, 10000);
    if (stop == STOP_RESET_LOW) return true;
    if (!put(s, GPIO(16) + 4, 2, 2)) return false;
    io->delay_us(io->ctx, 50000);
    if (stop == STOP_WLAN_RELEASED) return true;

    out->phase = HES_WIFI_LINK_CLOCKS;
    if (!bits(s, GCC + 0x6b004, 1, 0) ||
        !wait_bits(s, GCC + 0x6b004, 1u << 31, 1u << 31, 1000, 100) ||
        !bits(s, GCC + 0x6c000, 1, 0) ||
        !wait_bits(s, GCC + 0x6c000, 1u << 31, 1u << 31, 1000, 100) ||
        !bits(s, UINT64_C(0x01fd5044), 0, 1) ||
        !bits(s, GCC + 0x52008, 0, 0x6f) ||
        !bits(s, GCC + 0x52000, 0, (1u << 12) | (1u << 19) | (1u << 22)) ||
        !bits(s, GCC + 0x52018, 0, 1u << 31)) return false;
    io->delay_us(io->ctx, 1000);
    const unsigned clocks[] = {0x6b040, 0x6b044, 0x6b054, 0x6b074};
    for (unsigned i = 0; i < sizeof(clocks) / sizeof(clocks[0]); ++i)
        if (!wait_bits(s, GCC + clocks[i], 1u << 31, 0, 200, 50)) return false;
    if (stop == STOP_CLOCKS_READY) return true;

    out->phase = HES_WIFI_LINK_PHY;
    if (!bits(s, GCC + 0x6b07c, 0x7ff, 0x605) ||
        !get(s, GCC + 0x6b078, &v) || !put(s, GCC + 0x6b078, v | 1, 0) ||
        !wait_bits(s, GCC + 0x6b078, 1, 0, 100, 100) ||
        !bits(s, GCC + 0x6b090, 3, 2) ||
        !put(s, GCC + 0x6c01c, 1, 1) ||
        !put(s, GCC + 0x6c028, 1, 1)) return false;
    io->delay_us(io->ctx, 1000);
    if (!put(s, GCC + 0x6c01c, 0, 1) || !put(s, GCC + 0x6b000, 1, 1)) return false;
    io->delay_us(io->ctx, 1000);
    if (!put(s, GCC + 0x6b000, 0, 1)) return false;
    io->delay_us(io->ctx, 1000);
    /* Root and endpoint Bus Master remain off throughout this diagnostic. */
    if (!bits(s, PARF + 0x1b0, 1u << 8, 0) ||
        !get(s, DBI + 4, &command) || !put(s, DBI + 4, command & 0xfffb, 4) ||
        !put(s, PARF + 0x1000, 4, UINT32_MAX) ||
        !bits(s, PARF + 0x40, 1, 0) ||
        !put(s, PARF + 0x350, (uint32_t)DBI, UINT32_MAX) ||
        !put(s, PARF + 0x354, (uint32_t)(DBI >> 32), UINT32_MAX) ||
        !put(s, PARF + 0x634, (uint32_t)ATU, UINT32_MAX) ||
        !put(s, PARF + 0x638, (uint32_t)(ATU >> 32), UINT32_MAX) ||
        !put(s, PARF + 0x358, 0, UINT32_MAX) ||
        !put(s, PARF + 0x35c, 0x80000000, UINT32_MAX) ||
        !bits(s, PARF, 1u << 29, 0) ||
        !bits(s, PARF + 0x174, 0, 1u << 4) ||
        !bits(s, PARF + 0x20, 0, 1u << 5) ||
        !bits(s, PARF + 0x1a8, 0, 1u << 31)) return false;
    for (size_t i = 0; i < bytes; i += 4) {
        const unsigned off = qmp[i] | ((unsigned)qmp[i + 1] << 8);
        if (!put(s, PHY + off, qmp[i + 2], 0xff)) return false;
        if (qmp[i + 3]) io->delay_us(io->ctx, qmp[i + 3]);
    }
    if (!put(s, GCC + 0x6b090, 0, 3) ||
        !bits(s, GCC + 0x52008, 0, 1u << 4) ||
        !put(s, GCC + 0x6c028, 0, 1) ||
        !bits(s, PHY + 0x1400, 1, 0) ||
        !bits(s, PHY + 0x1444, 0, 3)) return false;
    io->delay_us(io->ctx, 1000);
    if (!wait_bits(s, PHY + 0x1414, 0x80, 0, 200, 100) ||
        !wait_bits(s, GCC + 0x6b064, 1u << 31, 0, 200, 100) ||
        !put(s, DBI + 0x18, 0x00ff0100, 0xffffff)) return false;
    out->phase = HES_WIFI_LINK_TRAIN;
    io->delay_us(io->ctx, 100000);
    if (!put(s, GPIO(102) + 4, 2, 2)) return false;
    io->delay_us(io->ctx, 1000);
    if (!bits(s, PARF + 0x1b0, 0, 1u << 8)) return false;
    bool linked = false;
    for (unsigned i = 0; i < 500; ++i) {
        if (!get(s, DBI + 0x728, &d0) || !get(s, DBI + 0x72c, &d1)) return false;
        if ((d1 & ((1u << 4) | (1u << 29))) == (1u << 4) && (d0 & 0x3f) == 0x11) {
            linked = true; out->link_ms = i; break;
        }
        io->delay_us(io->ctx, 1000);
    }
    if (!linked) return false;
    out->phase = HES_WIFI_LINK_CONFIG;
    if (!atu(s, 0, CFG, 0x01000000, 4096, 4) ||
        !get(s, CFG, &out->endpoint) || out->endpoint != EXPECTED ||
        !get(s, CFG + 8, &v) || (v >> 8) != HES_WCN_CLASS ||
        !get(s, CFG + 4, &command) ||
        !put(s, CFG + 4, command & 0xfff8, 7)) return false;
    /* Memory decode is disabled while sizing and assigning BAR0. PCI status
     * W1C bits are always written as zero, never echoed from a dword read. */
    out->phase = HES_WIFI_LINK_BAR;
    if (!get(s, CFG + 0x10, &v) || (v & 1) || (v & 6) == 6 || (v & 6) == 2 ||
        !put(s, CFG + 0x10, UINT32_MAX, 0) || !get(s, CFG + 0x10, &mask)) return false;
    out->bar_bytes = ~(mask & ~15u) + 1;
    if (out->bar_bytes != HES_WCN_OBSERVED_EP_SIZE || (mask & 15) != (v & 15)) return false;
    if (!put(s, CFG + 0x10, (uint32_t)BAR | (v & 15), UINT32_MAX) ||
        ((v & 6) == 4 && !put(s, CFG + 0x14, 0, UINT32_MAX)) ||
        !put(s, DBI + 0x20, 0x40504040, UINT32_MAX) ||
        !get(s, DBI + 4, &command) || !put(s, DBI + 4, (command & 0xfffb) | 2, 6) ||
        !atu(s, 0x200, BAR, BAR, HES_WCN_OBSERVED_EP_SIZE, 0) ||
        !get(s, CFG + 4, &command) || !put(s, CFG + 4, (command & 0xfffb) | 2, 6) ||
        !get(s, BAR + 0x224, &v) || !hes_honor_wifi_selector(v, true, &out->selector)) return false;
    out->phase = HES_WIFI_LINK_READY;
    return true;
}

bool hes_honor_wifi_link_run(const struct hes_honor_wifi_link_io *io,
    const uint8_t *qmp, size_t bytes, struct hes_honor_wifi_link_result *out)
{
    return run_link(io, qmp, bytes, out, RUN_FULL);
}

bool hes_honor_wifi_hold_reset_low(const struct hes_honor_wifi_link_io *io,
    const uint8_t *qmp, size_t bytes, struct hes_honor_wifi_link_result *out)
{
    return run_link(io, qmp, bytes, out, STOP_RESET_LOW);
}

bool hes_honor_wifi_hold_wlan_released(const struct hes_honor_wifi_link_io *io,
    const uint8_t *qmp, size_t bytes, struct hes_honor_wifi_link_result *out)
{
    return run_link(io, qmp, bytes, out, STOP_WLAN_RELEASED);
}

bool hes_honor_wifi_hold_clocks_ready(const struct hes_honor_wifi_link_io *io,
    const uint8_t *qmp, size_t bytes, struct hes_honor_wifi_link_result *out)
{
    return run_link(io, qmp, bytes, out, STOP_CLOCKS_READY);
}
