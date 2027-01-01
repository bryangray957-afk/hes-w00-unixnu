/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#include "HesFanTrialProto.h"

const struct hes_fan_trial_profile *hes_fan_trial_profile_for_pct(uint32_t pct)
{
	static const struct hes_fan_trial_profile low = { HES_FAN_TRIAL_PCT, HES_FAN_TRIAL_COUNT,
	    HES_FAN_TRIAL_RUN_MS, HES_FAN_TRIAL_BACKUP_MS };
	/* Six-bit PWM saturates at 63; 64 would overflow the hardware field. */
	static const struct hes_fan_trial_profile full = { 100U, 63U, 3000U, 5000U };
	return pct == low.pct ? &low : (pct == full.pct ? &full : 0);
}

bool hes_fan_trial_begin(struct hes_fan_trial_gate *gate, uint64_t now_ms)
{
	return hes_fan_trial_begin_for_pct(gate, now_ms, HES_FAN_TRIAL_PCT);
}

bool hes_fan_trial_begin_for_pct(struct hes_fan_trial_gate *gate, uint64_t now_ms, uint32_t pct)
{
	if (!gate || gate->used || gate->closed || !hes_fan_trial_profile_for_pct(pct)) return false;
	gate->started_ms = now_ms;
	gate->pct = pct;
	gate->used = true;
	gate->reference_gpio = false;
	return true;
}

bool hes_fan_trial_begin_reference(struct hes_fan_trial_gate *gate, uint64_t now_ms, uint32_t pct)
{
	if (!hes_fan_trial_begin_for_pct(gate, now_ms, pct)) return false;
	gate->reference_gpio = true;
	return true;
}

void hes_fan_trial_close(struct hes_fan_trial_gate *gate)
{
	if (gate) gate->closed = true;
}

bool hes_fan_trial_due(const struct hes_fan_trial_gate *gate, uint64_t now_ms, uint32_t delay_ms)
{
	return !gate || !gate->used || now_ms < gate->started_ms ||
	       now_ms - gate->started_ms >= delay_ms;
}

static bool stop_write(enum hes_fan_hw_block block, uint8_t reg, uint16_t value)
{
	if (block == HES_FAN_HW_POWER_GPIO) return reg == 0x44U && value == 0U;
	if (block == HES_FAN_HW_PWM_GPIO) return reg == 0x44U && value == 2U;
	if (block != HES_FAN_HW_PWM) return false;
	return (reg == 0x43U && (value == 0U || value == 0x20U)) ||
	       (reg == 0x46U && value == 0x24U) || (reg == 0x47U && value == 1U);
}

bool hes_fan_trial_write_allowed(struct hes_fan_trial_gate *gate, uint64_t now_ms,
                                 enum hes_fan_hw_block block, uint8_t reg,
                                 uint16_t value, unsigned bytes)
{
	if (!gate || !gate->used || block < HES_FAN_HW_PWM || block >= HES_FAN_HW_BLOCKS)
		return false;
	/* Expiry and clock regression latch closed even if a later clock sample
	 * would appear valid. Only the independently checked stop writes remain. */
	const struct hes_fan_trial_profile *profile = hes_fan_trial_profile_for_pct(gate->pct);
	if (!profile || hes_fan_trial_due(gate, now_ms, profile->run_ms)) gate->closed = true;
	if (bytes == 1U && value <= 0xFFU && stop_write(block, reg, value)) return true;
	if (gate->closed) return false;
	if (bytes == 2U) return block == HES_FAN_HW_PWM && reg == 0x44U && value == profile->count;
	if (bytes != 1U || value > 0xFFU) return false;
	if (block == HES_FAN_HW_PWM)
		return (reg == 0x41U && value == 3U) || (reg == 0x42U && value == 0x22U) ||
		       (reg == 0x46U && value == 0xA4U);
	if (block == HES_FAN_HW_FG_GPIO) {
		const uint8_t cfg[] = { 0U, 1U, 0U, 0U, 0U, 1U, 0x80U };
		return reg >= 0x40U && reg <= 0x46U &&
		       (value == cfg[reg - 0x40U] || (reg == 0x46U && value == 0U));
	}
	if (block == HES_FAN_HW_PWM_GPIO) {
		const uint8_t cfg[] = { 1U, 1U, 5U, 0U, 2U, 2U, 0x80U };
		return reg >= 0x40U && reg <= 0x46U &&
		       (value == cfg[reg - 0x40U] || (reg == 0x44U && value == 0x82U) ||
		        (reg == 0x46U && value == 0U));
	}
	/* Pinned Honor gpio(Power): mode=output, VIN1, pull-down, drive2.
	 * The former mode2/VIN0 handoff is read-only input to entryReady(). */
	const uint8_t reference[] = { 1U, 1U, 5U, 0U, 0U, 2U, 0x80U };
	const uint8_t legacy[] = { 2U, 0U, 4U, 0U, 0U, 1U, 0x80U };
	const uint8_t *cfg = gate->reference_gpio ? reference : legacy;
	return reg >= 0x40U && reg <= 0x46U &&
	       (value == cfg[reg - 0x40U] || (reg == 0x44U && value == 0x80U) ||
	        (reg == 0x46U && value == 0U));
}
