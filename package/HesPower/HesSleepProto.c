/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#include "HesSleepProto.h"
#include "HesPowerHw.h"

static bool press_edge(struct hes_sleep_key *key, bool pressed, bool valid)
{
	if (!valid) {
		key->pending = false;
		return false;
	}
	if (!key->initialized) {
		key->initialized = true;
		key->pressed = pressed;
		return false;
	}
	if (pressed == key->pressed) {
		key->pending = false;
		return false;
	}
	/* A binary input differing from the stable level twice has settled. */
	if (!key->pending) {
		key->pending = true;
		return false;
	}
	key->pending = false;
	key->pressed = pressed;
	return pressed;
}

uint32_t hes_sleep_keys_sample(struct hes_sleep_keys *keys, uint8_t pon_rt, bool pon_valid,
                               uint8_t kpdpwr_mask, uint32_t gpio101_io)
{
	if (!keys)
		return 0;
	uint32_t wake = 0;
	if (press_edge(&keys->power, (pon_rt & kpdpwr_mask) != 0, pon_valid))
		wake |= HES_SLEEP_WAKE_POWER;
	if (press_edge(&keys->vol_up, (gpio101_io & 1U) == 0, true))
		wake |= HES_SLEEP_WAKE_VOL_UP;
	return wake;
}

bool hes_sleep_thermal_ok(int32_t hottest_dc, bool thermal_fault)
{
	/* This also rejects the worker's -1000 sentinel and both int32 extremes. */
	return !thermal_fault && hottest_dc >= HES_TSENS_MIN_MC / 100 && hottest_dc < 750;
}

static bool valid_duty(uint32_t duty)
{
	return !duty || (duty >= HES_FAN_PWM_MIN_PCT && duty <= HES_FAN_PWM_MAX_PCT);
}

bool hes_sleep_fan_prepare(struct hes_sleep_fan *state, struct hes_sleep_fan_target *target,
                           int32_t hottest_dc, bool thermal_fault)
{
	if (!state || !target || state->parked || !valid_duty(target->duty_pct) ||
	    !hes_sleep_thermal_ok(hottest_dc, thermal_fault))
		return false;
	state->saved = *target;
	state->parked = true;
	*target = (struct hes_sleep_fan_target){0};
	return true;
}

bool hes_sleep_fan_restore(struct hes_sleep_fan *state, struct hes_sleep_fan_target *target)
{
	if (!state || !target || !state->parked)
		return false;
	const struct hes_sleep_fan_target saved = state->saved;
	*state = (struct hes_sleep_fan){0};
	if (!valid_duty(saved.duty_pct)) {
		/* Use the fan controller's fault duty only for an enabled fan. */
		*target = (struct hes_sleep_fan_target){
			saved.enabled ? HES_FAN_FALLBACK_PCT : 0U, saved.enabled
		};
		return false;
	}
	*target = saved;
	return true;
}

bool hes_sleep_ss3_ready(uint32_t state, int32_t osi_rc, uint64_t deadline,
                         bool has_board_tick, uint32_t off_failures)
{
	/* CNTV polling provides a finite deadline without a board watchdog tick. */
	return state == HES_SLEEP_KAANAPALI_SS3 && osi_rc == 0 && deadline != UINT64_MAX &&
	       !has_board_tick && off_failures == 0;
}
