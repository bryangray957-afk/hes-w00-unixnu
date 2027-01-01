/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#ifndef HES_HONOR_WIFI_LINK_H
#define HES_HONOR_WIFI_LINK_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
/* Thread context, single lifetime owner. No DMA, SMMU, MSI, BT reset or
 * network attachment occurs here. Error after the first write requires
 * quarantine and retained mappings until reboot. No automatic retry. */
struct hes_honor_wifi_link_io {
    void *ctx;
    bool (*read)(void *, uint64_t, uint32_t *);
    bool (*write)(void *, uint64_t, uint32_t);
    void (*delay_us)(void *, unsigned);
    int (*supplies)(void *, unsigned); /* 0 shared WCN; 1 PCIe PHY */
};
enum hes_honor_wifi_link_phase {
    HES_WIFI_LINK_IDLE, HES_WIFI_LINK_SUPPLIES, HES_WIFI_LINK_RESET,
    HES_WIFI_LINK_CLOCKS, HES_WIFI_LINK_PHY, HES_WIFI_LINK_TRAIN,
    HES_WIFI_LINK_CONFIG, HES_WIFI_LINK_BAR, HES_WIFI_LINK_READY
};
struct hes_honor_wifi_link_result {
    uint32_t phase, endpoint, selector, bar_bytes, link_ms;
    bool wrote;
};
/* QMP is a local stock-derived array of LE {u16 offset,u8 value,u8 delay}.
 * Validate the complete blob before supplies/MMIO. Offsets must fit the
 * PHY aperture and exclude the final reset/start, which the owner orders. */
bool hes_honor_wifi_qmp_valid(const uint8_t *, size_t);
bool hes_honor_wifi_link_run(const struct hes_honor_wifi_link_io *,
    const uint8_t *qmp, size_t bytes, struct hes_honor_wifi_link_result *);
/* Diagnostic prefix only: both reset outputs stay low, no PCIe clocks,
 * PHY, endpoint configuration or firmware selection. True means that the
 * requested prefix completed; it never means that a physical link exists.
 * Supplies/mappings and the single startup owner remain retained. */
bool hes_honor_wifi_hold_reset_low(const struct hes_honor_wifi_link_io *,
    const uint8_t *qmp, size_t bytes, struct hes_honor_wifi_link_result *);
/* Next diagnostic checkpoint: after the same low prefix, release WLAN_EN,
 * wait 50 ms and stop with PERST still low. No PCIe clocks/link/DMA. True
 * denotes only this checkpoint, never a radio or network-ready result. */
bool hes_honor_wifi_hold_wlan_released(const struct hes_honor_wifi_link_io *,
    const uint8_t *qmp, size_t bytes, struct hes_honor_wifi_link_result *);
/* Clock-stage checkpoint: perform the same WLAN-high/PERST-low prefix,
 * finish the bounded clock sequence, then stop before PHY or RCG work.
 * Clock status readback is not a physical-link or networking result.
 * Both success and failure retain mappings/votes without cleanup/retry. */
bool hes_honor_wifi_hold_clocks_ready(const struct hes_honor_wifi_link_io *,
    const uint8_t *qmp, size_t bytes, struct hes_honor_wifi_link_result *);
/* Explicit opt-in startup: mode 1 normal, mode 2 bounded diagnostic output,
 * mode 3 traced reset-low prefix (intentional stop before WLAN release).
 * Mode 4 traced WLAN release with PERST low (intentional pre-clock stop).
 * Mode 5 traced clock-stage stop with PERST low (before PHY/RCG work).
 * True reserves Wi-Fi startup even when
 * rejecting an invalid value, so the legacy Stage can never run beside it. */
bool hes_honor_wifi_link_start(void);
#ifdef __cplusplus
}
#endif
#endif
