/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#ifndef HES_BATTERY_OCV_H
#define HES_BATTERY_OCV_H

#include "HesPowerProto.h"

#ifdef __cplusplus
extern "C" {
#endif

/* One filter per pack. Zero on startup, link loss or return to a real gauge. */
struct hes_battery_ocv {
	uint32_t ema_uv; /* zero until the first valid sample */
	uint32_t percent;
};

/* Piecewise linear, rounded to the nearest percent and saturated at both ends. */
uint32_t hes_battery_ocv_percent(uint32_t ocv_mv);

/* Boot #2 BATTMGR reports uV and signed mA, positive on discharge.
 * The worker supplies the hottest valid TSENS sample in tenths of a degree.
 * On failure neither the filter nor the output is changed. */
bool hes_battery_ocv_estimate(struct hes_battery_ocv *state, const struct hes_power_poll *poll,
                              int32_t tsens_dc, struct hes_battery *out);

#ifdef __cplusplus
}
#endif
#endif
