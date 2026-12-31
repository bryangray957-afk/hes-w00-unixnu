/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#include "HesBatteryOcv.h"

/* BXCZGA_10000_4530, 1S 10000 mAh. Provisional resting-voltage curve.
 * 4.53 V is the terminal limit. Allow headroom above the full resting point.
 * Live Boot #5: 40 mV / 1225 mA gives about 33 milliohms. */
#define PACK_MOHM       33
#define MAX_IR_UV       200000
#define EMPTY_UV        3400000U
#define FULL_UV         4480000U

static const struct {
	uint32_t uv;
	uint32_t pct;
} curve[] = {
	{ EMPTY_UV, 0 }, { 3550000, 3 }, { 3650000, 8 }, { 3720000, 15 },
	{ 3780000, 25 }, { 3830000, 35 }, { 3900000, 50 }, { 3980000, 60 },
	{ 4090000, 70 }, { 4210000, 80 }, { 4340000, 90 }, { FULL_UV, 100 }
};

/* Keep two fractional digits for the Schmitt thresholds. */
static uint32_t hundredths(uint32_t uv)
{
	if (uv <= EMPTY_UV)
		return 0;
	for (size_t i = 1; i < sizeof(curve) / sizeof(curve[0]); ++i) {
		if (uv <= curve[i].uv) {
			uint32_t span = curve[i].uv - curve[i - 1].uv;
			uint32_t rise = (curve[i].pct - curve[i - 1].pct) * 100U;
			uint64_t delta = (uint64_t)(uv - curve[i - 1].uv) * rise;
			return curve[i - 1].pct * 100U + (uint32_t)((delta + span / 2U) / span);
		}
	}
	return 10000U;
}

uint32_t hes_battery_ocv_percent(uint32_t ocv_mv)
{
	if (ocv_mv >= FULL_UV / 1000U)
		return 100;
	return (hundredths(ocv_mv * 1000U) + 50U) / 100U;
}

bool hes_battery_ocv_estimate(struct hes_battery_ocv *state, const struct hes_power_poll *poll,
                              int32_t tsens_dc, struct hes_battery *out)
{
	const uint32_t need = (1U << HES_BAT_STATUS) | (1U << HES_BAT_PRESENT) |
	                      (1U << HES_BAT_VOLTAGE) | (1U << HES_BAT_CURRENT);
	if (!state || !out || !hes_power_is_placeholder_gauge(poll) ||
	    (poll->valid & need) != need || poll->raw[HES_BAT_PRESENT] != 1 ||
	    tsens_dc < HES_TSENS_MIN_MC / 100 || tsens_dc > 1200)
		return false;
	const int32_t uv = poll->raw[HES_BAT_VOLTAGE];
	const int32_t ma = poll->raw[HES_BAT_CURRENT];
	const int32_t status = poll->raw[HES_BAT_STATUS];
	if (uv < (int32_t)EMPTY_UV || uv > 4530000 || ma < -30000 || ma > 30000 ||
	    status < HES_BAT_CHARGING || status > HES_BAT_FULL)
		return false;

	/* mA * milliohms = uV. Both operands are bounded before multiplying. */
	int32_t ir = ma * PACK_MOHM;
	if (ir > MAX_IR_UV)
		ir = MAX_IR_UV;
	if (ir < -MAX_IR_UV)
		ir = -MAX_IR_UV;
	uint32_t ocv = (uint32_t)(uv + ir);
	if (ocv < EMPTY_UV)
		ocv = EMPTY_UV;
	if (ocv > FULL_UV)
		ocv = FULL_UV;

	/* Alpha 1/8 on compensated voltage. Move the integer display only
	 * beyond +/-0.8 percentage points from the last reported value. */
	bool first = state->ema_uv == 0;
	state->ema_uv = first ? ocv : (7U * state->ema_uv + ocv + 4U) / 8U;
	uint32_t pct = hundredths(state->ema_uv);
	uint32_t prior = state->percent * 100U;
	if (first || pct >= prior + 80U || pct + 80U <= prior)
		state->percent = (pct + 50U) / 100U;

	int32_t temp_dc = tsens_dc;
	if ((poll->valid & (1U << HES_BAT_TEMP)) != 0U) {
		const int32_t temp = poll->raw[HES_BAT_TEMP];
		if (temp != 2700 && temp >= -2000 && temp <= 8500)
			temp_dc = temp / 10;
	}

	/* Boot #2 can report CHARGING under net discharge. Use measured flow
	 * for this fallback only, independent of USB connection state. */
	*out = (struct hes_battery){
		.status = ma > 0 ? HES_BAT_DISCHARGING : ma < 0 ? HES_BAT_CHARGING :
		          status == HES_BAT_FULL ? HES_BAT_FULL : HES_BAT_NOT_CHARGING,
		.percent = state->percent,
		.voltage_mv = (uint32_t)uv / 1000U,
		.net_ma = -ma,
		.temp_deci_c = temp_dc
	};
	return true;
}
