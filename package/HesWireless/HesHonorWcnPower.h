/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#ifndef HES_HONOR_WCN_POWER_H
#define HES_HONOR_WCN_POWER_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
enum hes_honor_wcn_supplies { HES_HONOR_WCN_SHARED, HES_HONOR_WCN_PCIE_PHY };
struct hes_honor_wcn_vote { uint32_t addresses[3], values[3], count, wait_ms; };
struct hes_honor_wcn_power_plan { struct hes_honor_wcn_vote votes[10]; unsigned count; };
/* Resolve the complete plan before any power write. Unchanged on failure. */
bool hes_honor_wcn_power_plan(const uint8_t *db, size_t bytes,
    enum hes_honor_wcn_supplies, struct hes_honor_wcn_power_plan *out);
struct hes_honor_bt_reset_io {
    void *ctx;
    int (*channel_owner)(void *, uint32_t *);
    int (*read)(void *, uint8_t, uint8_t *);
    int (*write)(void *, uint8_t, uint8_t);
};
/* IO is restricted by its platform adapter to SPMI bus 1, PPID 0x98c. */
int hes_honor_wcn_bt_set_reset(const struct hes_honor_bt_reset_io *, bool high);
/* Thread-context platform calls. The opt-in Honor link owner uses these. A failed
 * hardware sequence remains quarantined; shared votes are never unvoted. */
int hes_honor_wcn_power_get(unsigned radio); /* 0 WLAN, 1 BT */
int hes_honor_pcie0_phy_power_get(void);
int hes_honor_wcn_bt_reset(bool high);
#ifdef __cplusplus
}
#endif
#endif
