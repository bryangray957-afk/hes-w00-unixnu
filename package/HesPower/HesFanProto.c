/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#include "HesFanProto.h"

_Static_assert(HES_FAN_OFF_MC < HES_FAN_ON_MC && HES_FAN_ON_MC < HES_FAN_FULL_MC,
               "fan curve requires hysteresis and a positive ramp");
_Static_assert(0U < HES_FAN_PWM_MIN_PCT && HES_FAN_PWM_MIN_PCT <= HES_FAN_FALLBACK_PCT &&
               HES_FAN_FALLBACK_PCT == HES_FAN_PWM_MAX_PCT && HES_FAN_PWM_MAX_PCT <= 100U,
               "faults must command the highest safe running duty");

uint32_t hes_fan_clamp_pwm(int32_t requested_pct)
{
	if (requested_pct < (int32_t)HES_FAN_PWM_MIN_PCT)
		return HES_FAN_PWM_MIN_PCT;
	if (requested_pct > (int32_t)HES_FAN_PWM_MAX_PCT)
		return HES_FAN_PWM_MAX_PCT;
	return (uint32_t)requested_pct;
}

bool hes_fan_rpm(uint32_t pulses, uint32_t window_ms, uint32_t pulses_per_rev, uint32_t *rpm)
{
	if (!rpm || !window_ms || !pulses_per_rev)
		return false;
	const uint64_t denominator = (uint64_t)window_ms * pulses_per_rev;
	const uint64_t value = (uint64_t)pulses * 60000U / denominator;
	if (value > UINT32_MAX)
		return false;
	*rpm = (uint32_t)value;
	return true;
}

static bool fresh(uint64_t now, uint64_t stamp)
{
	return stamp <= now && now - stamp < HES_FAN_STALE_MS;
}

static enum hes_fan_tach_status check_tach(uint64_t now, const struct hes_fan_tach *tach,
                                            uint32_t *rpm)
{
	if (!tach || !fresh(now, tach->end_ms) || tach->window_ms > HES_FAN_STALE_MS ||
	    tach->window_ms > tach->end_ms ||
	    !hes_fan_rpm(tach->pulses, tach->window_ms, tach->pulses_per_rev, rpm) ||
	    *rpm > HES_FAN_RPM_UPPER_BOUND)
		return HES_FAN_TACH_FAULT;
	return *rpm < HES_FAN_RPM_LOWER_BOUND ? HES_FAN_TACH_STALL : HES_FAN_TACH_OK;
}

static uint32_t curve(int32_t mc, bool running)
{
	if (mc <= HES_FAN_OFF_MC || (!running && mc < HES_FAN_ON_MC))
		return 0U;
	if (mc <= HES_FAN_ON_MC)
		return HES_FAN_PWM_MIN_PCT;
	if (mc >= HES_FAN_FULL_MC)
		return HES_FAN_PWM_MAX_PCT;

	const int32_t rise = (int32_t)(HES_FAN_PWM_MAX_PCT - HES_FAN_PWM_MIN_PCT);
	const int32_t delta = (mc - HES_FAN_ON_MC) * rise / (HES_FAN_FULL_MC - HES_FAN_ON_MC);
	return hes_fan_clamp_pwm((int32_t)HES_FAN_PWM_MIN_PCT + delta);
}

uint32_t hes_fan_step(struct hes_fan_state *state, uint64_t now_ms,
                      const struct hes_fan_thermal *thermal, const struct hes_fan_tach *tach)
{
	if (!state)
		return HES_FAN_FALLBACK_PCT;

	const bool running = state->duty_pct != 0U;
	state->thermal_fault = !thermal || thermal->status != HES_FAN_SENSOR_OK ||
	    !fresh(now_ms, thermal->sampled_ms) ||
	    thermal->hottest_mc < HES_TSENS_MIN_MC || thermal->hottest_mc > HES_TSENS_MAX_MC;
	state->rpm = 0U;
	state->tach_status = running ? check_tach(now_ms, tach, &state->rpm) : HES_FAN_TACH_IDLE;

	/* Faults take precedence over all requests to stop, including a cold
	 * but stale last sample. A fault also latches the running hysteresis. */
	if (state->thermal_fault || state->tach_status == HES_FAN_TACH_STALL ||
	    state->tach_status == HES_FAN_TACH_FAULT)
		state->duty_pct = HES_FAN_FALLBACK_PCT;
	else
		state->duty_pct = curve(thermal->hottest_mc, running);
	return state->duty_pct;
}
