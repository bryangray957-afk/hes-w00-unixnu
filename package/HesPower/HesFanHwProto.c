/* SPDX-License-Identifier: BSD-2-Clause-Patent */
/* Independently expressed board transactions from saved HES-W00 observations.
 * No vendor code, MMIO, delay, GPIO IRQ, or generic PMIC layout inference. */
#include "HesFanHwProto.h"
#include "HesPowerHw.h"
#include "HesSpmiProto.h"

struct gpio_config {
	uint8_t mode, vin, pull, source, drive;
};

static const struct gpio_config pwm_gpio = { 1U, 1U, 5U, 2U, 2U };
static const struct gpio_config fg_gpio = { 0U, 1U, 0U, 0U, 1U };
static const struct gpio_config power_gpio = { 2U, 0U, 4U, 0U, 1U };

bool hes_fan_hw_endpoint(enum hes_fan_hw_block block, uint32_t *bus, uint32_t *ppid)
{
	if (!bus || !ppid)
		return false;
	switch (block) {
	case HES_FAN_HW_PWM: *bus = HES_FAN_PWM_BUS; *ppid = HES_FAN_PWM_PPID; break;
	case HES_FAN_HW_PWM_GPIO: *bus = HES_FAN_PWM_GPIO_BUS; *ppid = HES_FAN_PWM_GPIO_PPID; break;
	case HES_FAN_HW_FG_GPIO: *bus = HES_FAN_FG_GPIO_BUS; *ppid = HES_FAN_FG_GPIO_PPID; break;
	case HES_FAN_HW_POWER_GPIO: *bus = HES_FAN_PWR_GPIO_BUS; *ppid = HES_FAN_PWR_GPIO_PPID; break;
	default: return false;
	}
	return true;
}

bool hes_fan_hw_identity_matches(const struct hes_fan_hw_identity ids[HES_FAN_HW_BLOCKS])
{
	static const uint8_t types[] = { 0x13U, 0x10U, 0x10U, 0x10U };
	static const uint8_t subs[] = { 0x0BU, 0x13U, 0x15U, 0x12U };
	if (!ids)
		return false;
	for (unsigned i = 0U; i < HES_FAN_HW_BLOCKS; ++i)
		if (ids[i].type != types[i] || ids[i].subtype != subs[i] ||
		    ids[i].owner != HES_SPMI_OWNER_EE0)
			return false;
	return true;
}

bool hes_fan_hw_candidate_count(uint32_t pct, uint8_t *count)
{
	if (!count || pct > 100U || (pct != 0U && pct < HES_FAN_DT_MIN_PWM))
		return false;
	const uint32_t value = pct * 64U / 100U;
	*count = (uint8_t)(value > 63U ? 63U : value);
	return true;
}

static bool valid_io(const struct hes_fan_hw_io *io)
{
	return io && io->owner && io->read8 && io->write8 && io->write16le;
}

static int check_identity(const struct hes_fan_hw_io *io)
{
	struct hes_fan_hw_identity ids[HES_FAN_HW_BLOCKS] = { { 0U, 0U, 0U } };
	for (unsigned i = 0U; i < HES_FAN_HW_BLOCKS; ++i) {
		const enum hes_fan_hw_block b = (enum hes_fan_hw_block)i;
		int rc = io->owner(io->ctx, b, &ids[i].owner);
		if (rc == 0) rc = io->read8(io->ctx, b, 0x04U, &ids[i].type);
		if (rc == 0) rc = io->read8(io->ctx, b, 0x05U, &ids[i].subtype);
		if (rc != 0) return rc;
	}
	if (!hes_fan_hw_identity_matches(ids)) return HES_SPMI_EACCES;
	/* Stock explicitly clears analogue selection on the two output GPIOs.
	 * This candidate does not write 0x4A: reject an unconfirmed selection. */
	const enum hes_fan_hw_block outputs[] = { HES_FAN_HW_POWER_GPIO, HES_FAN_HW_PWM_GPIO };
	for (unsigned i = 0U; i < 2U; ++i) {
		uint8_t value = 0U;
		const int rc = io->read8(io->ctx, outputs[i], 0x4AU, &value);
		if (rc != 0) return rc;
		if (value != 0U) return HES_SPMI_EACCES;
	}
	return 0;
}

static int expect(const struct hes_fan_hw_io *io, enum hes_fan_hw_block b,
                   uint8_t reg, uint8_t expected)
{
	uint8_t value = 0U;
	const int rc = io->read8(io->ctx, b, reg, &value);
	return rc != 0 ? rc : (value == expected ? 0 : HES_SPMI_EIO);
}

static int write_checked(const struct hes_fan_hw_io *io, enum hes_fan_hw_block b,
                          uint8_t reg, uint8_t value)
{
	const int rc = io->write8(io->ctx, b, reg, value);
	return rc != 0 ? rc : expect(io, b, reg, value);
}

static int check_pwm_enable(const struct hes_fan_hw_io *io, bool running)
{
	uint8_t value = 0U;
	const int rc = io->read8(io->ctx, HES_FAN_HW_PWM, 0x46U, &value);
	/* Stock requests A4/24, but this device stably reads 80/00. Ignore only
	 * the two non-retained bits, never the enable bit or unexpected bits. */
	return rc != 0 ? rc : ((value & 0xDBU) == (running ? 0x80U : 0U) ? 0 : HES_SPMI_EIO);
}

static int pwm_glitch_window(const struct hes_fan_hw_io *io, bool open)
{
	uint8_t value = 0U;
	const int rc = io->read8(io->ctx, HES_FAN_HW_PWM, 0x43U, &value);
	if (rc != 0) return rc;
	/* Stock sets bit5 before updates and clears it after sync. Preserve all
	 * other fields; the final fixed-layout check still requires 0x43 == 0. */
	value = (uint8_t)((value & 0xDFU) | (open ? 0x20U : 0U));
	return write_checked(io, HES_FAN_HW_PWM, 0x43U, value);
}

static int pwm_duty(const struct hes_fan_hw_io *io, uint8_t count)
{
	int rc = io->write16le(io->ctx, HES_FAN_HW_PWM, 0x44U, count);
	if (rc == 0) rc = expect(io, HES_FAN_HW_PWM, 0x44U, count);
	if (rc == 0) rc = expect(io, HES_FAN_HW_PWM, 0x45U, 0U);
	return rc;
}

static int pwm_apply(const struct hes_fan_hw_io *io, uint8_t count, bool running)
{
	int rc = pwm_glitch_window(io, true);
	if (rc == 0 && running) {
		rc = write_checked(io, HES_FAN_HW_PWM, 0x41U, 3U);
		if (rc == 0) rc = write_checked(io, HES_FAN_HW_PWM, 0x42U, 0x22U);
		if (rc == 0) rc = pwm_duty(io, count);
	}
	if (rc == 0) rc = io->write8(io->ctx, HES_FAN_HW_PWM, 0x46U, running ? 0xA4U : 0x24U);
	if (rc == 0) rc = check_pwm_enable(io, running);
	/* Both stock running applies repeat the two-byte duty after enabling. */
	if (rc == 0 && running) rc = pwm_duty(io, count);
	/* Sync is a strobe on both enable and disable; do not expect a stable 1. */
	if (rc == 0) rc = io->write8(io->ctx, HES_FAN_HW_PWM, 0x47U, 1U);
	if (rc == 0) rc = pwm_glitch_window(io, false);
	return rc;
}

static int gpio_configure(const struct hes_fan_hw_io *io, enum hes_fan_hw_block b,
                           const struct gpio_config *cfg)
{
	/* Configure digital fields only while the peripheral is disabled. 0x4A
	 * is deliberately untouched: no analogue pass-through is selected. */
	const struct hes_spmi_reg_write seq[] = {
		{ 0x46U, 0U }, { 0x44U, cfg->source }, { 0x41U, cfg->vin },
		{ 0x42U, cfg->pull }, { 0x45U, cfg->drive }, { 0x43U, 0U },
		{ 0x40U, cfg->mode }, { 0x46U, 0x80U }
	};
	for (unsigned i = 0U; i < sizeof(seq) / sizeof(seq[0]); ++i) {
		const int rc = write_checked(io, b, seq[i].reg, seq[i].value);
		if (rc != 0) return rc;
	}
	return 0;
}

static int check_gpio(const struct hes_fan_hw_io *io, enum hes_fan_hw_block b,
                       const struct gpio_config *cfg, uint8_t source)
{
	const uint8_t expected[] = { cfg->mode, cfg->vin, cfg->pull, 0U, source, cfg->drive, 0x80U };
	for (unsigned i = 0U; i < sizeof(expected); ++i) {
		const int rc = expect(io, b, (uint8_t)(0x40U + i), expected[i]);
		if (rc != 0) return rc;
	}
	return 0;
}

static int check_outputs(const struct hes_fan_hw_io *io, uint8_t count, bool running)
{
	int rc = expect(io, HES_FAN_HW_PWM, 0x40U, 0U);
	if (rc == 0) rc = expect(io, HES_FAN_HW_PWM, 0x43U, 0U);
	if (rc == 0) rc = check_gpio(io, HES_FAN_HW_POWER_GPIO, &power_gpio, running ? 0x80U : 0U);
	if (rc == 0) rc = check_gpio(io, HES_FAN_HW_PWM_GPIO, &pwm_gpio, running ? 0x82U : 2U);
	if (rc == 0) rc = check_gpio(io, HES_FAN_HW_FG_GPIO, &fg_gpio, 0U);
	if (rc == 0) rc = check_pwm_enable(io, running);
	if (rc == 0 && running) {
		rc = expect(io, HES_FAN_HW_PWM, 0x41U, 3U);
		if (rc == 0) rc = expect(io, HES_FAN_HW_PWM, 0x42U, 0x22U);
		if (rc == 0) rc = expect(io, HES_FAN_HW_PWM, 0x44U, count);
		if (rc == 0) rc = expect(io, HES_FAN_HW_PWM, 0x45U, 0U);
	}
	return rc;
}

static int recover(const struct hes_fan_hw_io *io, struct hes_fan_hw_state *state, int error)
{
	/* A failed/timeout write may have taken effect. Always try all three
	 * shutdowns, even after another failure; never claim cooling is active. */
	const enum hes_fan_hw_block blocks[] = { HES_FAN_HW_POWER_GPIO, HES_FAN_HW_PWM_GPIO };
	const uint8_t values[] = { 0U, 2U };
	state->prepared = false;
	state->faulted = true;
	state->output = HES_FAN_HW_UNKNOWN;
	state->requested_pct = 0U;
	state->error = error;
	state->recovery_error = 0;
	for (unsigned i = 0U; i < 2U; ++i) {
		const int rc = io->write8(io->ctx, blocks[i], 0x44U, values[i]);
		if (rc != 0 && state->recovery_error == 0) state->recovery_error = rc;
	}
	/* Each recovery step runs even if an earlier one failed, including the
	 * final glitch clear. Never leave bit5 set just because sync failed. */
	int rc = pwm_glitch_window(io, true);
	if (rc != 0 && state->recovery_error == 0) state->recovery_error = rc;
	rc = io->write8(io->ctx, HES_FAN_HW_PWM, 0x46U, 0x24U);
	if (rc != 0 && state->recovery_error == 0) state->recovery_error = rc;
	rc = io->write8(io->ctx, HES_FAN_HW_PWM, 0x47U, 1U);
	if (rc != 0 && state->recovery_error == 0) state->recovery_error = rc;
	rc = pwm_glitch_window(io, false);
	if (rc != 0 && state->recovery_error == 0) state->recovery_error = rc;
	bool stopped = true;
	/* Read every shutdown field independently, even after a failed read. */
	for (unsigned i = 0U; i < 4U; ++i) {
		if (i < 2U) rc = expect(io, blocks[i], 0x44U, values[i]);
		else if (i == 2U) rc = check_pwm_enable(io, false);
		else rc = expect(io, HES_FAN_HW_PWM, 0x43U, 0U);
		if (rc != 0) {
			stopped = false;
			if (state->recovery_error == 0) state->recovery_error = rc;
		}
	}
	if (stopped) state->output = HES_FAN_HW_STOPPED;
	return error;
}

int hes_fan_hw_candidate_prepare(const struct hes_fan_hw_io *io, struct hes_fan_hw_state *state)
{
	if (!valid_io(io) || !state) return HES_SPMI_EINVAL;
	*state = (struct hes_fan_hw_state){ false, false, HES_FAN_HW_UNKNOWN, 0U, 0, 0 };
	/* No write, including recovery, is allowed before identity/owner checks. */
	int rc = check_identity(io);
	if (rc != 0) {
		state->faulted = true;
		state->error = rc;
		return rc;
	}
	/* Reset unknown inherited output first. Power precedes PWM on stock
	 * transitions. Disabled peripherals are configured before enabling. */
	rc = write_checked(io, HES_FAN_HW_POWER_GPIO, 0x44U, 0U);
	if (rc == 0) rc = write_checked(io, HES_FAN_HW_PWM_GPIO, 0x44U, 2U);
	if (rc == 0) rc = pwm_apply(io, 0U, false);
	if (rc == 0) rc = gpio_configure(io, HES_FAN_HW_POWER_GPIO, &power_gpio);
	if (rc == 0) rc = gpio_configure(io, HES_FAN_HW_PWM_GPIO, &pwm_gpio);
	if (rc == 0) rc = gpio_configure(io, HES_FAN_HW_FG_GPIO, &fg_gpio);
	if (rc == 0) rc = check_outputs(io, 0U, false);
	if (rc != 0) return recover(io, state, rc);
	state->prepared = true;
	state->output = HES_FAN_HW_STOPPED;
	return 0;
}

int hes_fan_hw_candidate_apply(const struct hes_fan_hw_io *io, struct hes_fan_hw_state *state,
                              uint32_t pct)
{
	uint8_t count = 0U;
	if (!valid_io(io) || !state || !hes_fan_hw_candidate_count(pct, &count))
		return HES_SPMI_EINVAL;
	if (!state->prepared || state->faulted) return HES_SPMI_EACCES;
	/* Recheck ownership/identity before every transaction; do not write a
	 * shutdown to a peripheral whose identity can no longer be established. */
	int rc = check_identity(io);
	if (rc != 0) {
		state->prepared = false;
		state->faulted = true;
		state->output = HES_FAN_HW_UNKNOWN;
		state->requested_pct = 0U;
		state->error = rc;
		state->recovery_error = 0;
		return rc;
	}
	const bool running = pct != 0U;
	/* Validate the prior full readback, including the FG input configuration,
	 * before touching power. A cached percentage alone is not hardware state. */
	uint8_t previous_count = 0U;
	(void)hes_fan_hw_candidate_count(state->requested_pct, &previous_count);
	rc = check_outputs(io, previous_count, state->output == HES_FAN_HW_RUNNING);
	if (rc == 0 && running != (state->output == HES_FAN_HW_RUNNING)) {
		rc = write_checked(io, HES_FAN_HW_POWER_GPIO, 0x44U, running ? 0x80U : 0U);
		if (rc == 0) rc = write_checked(io, HES_FAN_HW_PWM_GPIO, 0x44U, running ? 0x82U : 2U);
	}
	if (rc == 0) rc = pwm_apply(io, count, running);
	if (rc == 0) rc = check_outputs(io, count, running);
	if (rc != 0) return recover(io, state, rc);
	state->output = running ? HES_FAN_HW_RUNNING : HES_FAN_HW_STOPPED;
	state->requested_pct = pct;
	state->error = 0;
	state->recovery_error = 0;
	return 0;
}

static int stop_identity(const struct hes_fan_hw_io *io, enum hes_fan_hw_block block)
{
	uint32_t owner = 0xFFU;
	uint8_t type = 0U, sub = 0U, analogue = 0xFFU;
	const uint8_t expected_type = block == HES_FAN_HW_PWM ? 0x13U : 0x10U;
	const uint8_t expected_sub = block == HES_FAN_HW_PWM ? 0x0BU :
	                             (block == HES_FAN_HW_PWM_GPIO ? 0x13U : 0x12U);
	int rc = io->owner(io->ctx, block, &owner);
	if (rc == 0) rc = io->read8(io->ctx, block, 4U, &type);
	if (rc == 0) rc = io->read8(io->ctx, block, 5U, &sub);
	if (rc != 0) return rc;
	if (owner != HES_SPMI_OWNER_EE0 || type != expected_type || sub != expected_sub)
		return HES_SPMI_EACCES;
	if (block != HES_FAN_HW_PWM) {
		rc = io->read8(io->ctx, block, 0x4AU, &analogue);
		if (rc != 0) return rc;
		if (analogue != 0U) return HES_SPMI_EACCES;
	}
	return 0;
}

static void stop_error(struct hes_fan_hw_stop_result *result, int error)
{
	if (error != 0 && result->error == 0) result->error = error;
}

int hes_fan_hw_stop(const struct hes_fan_hw_io *io, struct hes_fan_hw_stop_result *result)
{
	if (!result) return HES_SPMI_EINVAL;
	*result = (struct hes_fan_hw_stop_result){ 0U, 0, HES_FAN_HW_UNKNOWN };
	if (!io || !io->owner || !io->read8 || !io->write8) {
		result->error = HES_SPMI_EINVAL;
		return result->error;
	}
	const enum hes_fan_hw_block outputs[] = { HES_FAN_HW_POWER_GPIO, HES_FAN_HW_PWM_GPIO };
	const uint8_t values[] = { 0U, 2U };
	for (unsigned i = 0U; i < 2U; ++i) {
		const int identity = stop_identity(io, outputs[i]);
		stop_error(result, identity);
		if (identity != 0) continue;
		/* An error/timeout may still have applied; read back independently. */
		stop_error(result, io->write8(io->ctx, outputs[i], 0x44U, values[i]));
		const int rc = expect(io, outputs[i], 0x44U, values[i]);
		stop_error(result, rc);
		if (rc == 0) result->verified |= i == 0U ? HES_FAN_STOP_POWER : HES_FAN_STOP_PWM_GPIO;
	}
	const int identity = stop_identity(io, HES_FAN_HW_PWM);
	stop_error(result, identity);
	if (identity == 0) {
		/* Do not short circuit any shutdown stage, including final bit clear. */
		stop_error(result, pwm_glitch_window(io, true));
		stop_error(result, io->write8(io->ctx, HES_FAN_HW_PWM, 0x46U, 0x24U));
		stop_error(result, io->write8(io->ctx, HES_FAN_HW_PWM, 0x47U, 1U));
		stop_error(result, pwm_glitch_window(io, false));
		int rc = check_pwm_enable(io, false);
		stop_error(result, rc);
		if (rc == 0) result->verified |= HES_FAN_STOP_PWM;
		rc = expect(io, HES_FAN_HW_PWM, 0x43U, 0U);
		stop_error(result, rc);
		if (rc == 0) result->verified |= HES_FAN_STOP_GLITCH;
	}
	if (result->verified == HES_FAN_STOP_ALL) result->output = HES_FAN_HW_STOPPED;
	return result->error;
}
