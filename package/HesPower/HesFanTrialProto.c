/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#include "HesFanTrialProto.h"

bool hes_fan_trial_begin(struct hes_fan_trial_gate *gate, uint64_t now_ms)
{
	if (!gate || gate->used || gate->closed) return false;
	gate->started_ms = now_ms;
	gate->used = true;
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
	if (hes_fan_trial_due(gate, now_ms, HES_FAN_TRIAL_RUN_MS)) gate->closed = true;
	if (bytes == 1U && value <= 0xFFU && stop_write(block, reg, value)) return true;
	if (gate->closed) return false;
	if (bytes == 2U) return block == HES_FAN_HW_PWM && reg == 0x44U && value == HES_FAN_TRIAL_COUNT;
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
	const uint8_t cfg[] = { 2U, 0U, 4U, 0U, 0U, 1U, 0x80U };
	return reg >= 0x40U && reg <= 0x46U &&
	       (value == cfg[reg - 0x40U] || (reg == 0x44U && value == 0x80U) ||
	        (reg == 0x46U && value == 0U));
}
