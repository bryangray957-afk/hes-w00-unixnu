/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#include "HesAw8693xProto.h"
#include "HesAudioHapticsHw.h"

bool hes_aw8693x_chip_id_valid(uint32_t chip_id)
{
	/* Only variants covered by the AW8693X v1.4 identification table. */
	return chip_id == 0x9370U || chip_id == 0x9380U;
}

uint8_t hes_aw8693x_clamp_gain(uint32_t gain)
{
	return (uint8_t)(gain > HES_AW_GAIN_MAX ? HES_AW_GAIN_MAX : gain);
}

uint32_t hes_aw8693x_f0_decihz(uint16_t period)
{
	/* CONTRD14:15 counts a 384 kHz clock. Zero means no measurement. */
	return period ? (3840000U + period / 2U) / period : 0U;
}

bool hes_aw8693x_calibrate(uint32_t measured_decihz, struct hes_aw_calibration *out)
{
	const uint32_t tolerance = HES_AW_F0_DECIHZ * HES_AW_F0_TOLERANCE_PCT / 100U;
	if (!out || measured_decihz < HES_AW_F0_DECIHZ - tolerance ||
	    measured_decihz > HES_AW_F0_DECIHZ + tolerance)
		return false;

	/* Estimate the change from a nominal-frequency waveform. Round nearest,
	 * ties away from zero. Bound the input before signed arithmetic. */
	int32_t error = (int32_t)measured_decihz - (int32_t)HES_AW_F0_DECIHZ;
	int32_t divisor = (int32_t)HES_AW_F0_DECIHZ * 24;
	int32_t magnitude = (error < 0 ? -error : error) * 10000;
	int32_t steps = (magnitude + divisor / 2) / divisor;
	if (error < 0)
		steps = -steps;
	if (steps < -64 || steps > 63)
		return false;
	out->error_decihz = (int16_t)error;
	out->steps = (int8_t)steps;
	out->trim_code = (uint8_t)((uint32_t)steps & 0x7FU);
	return true;
}

bool hes_aw8693x_duration_valid(uint32_t duration_ms)
{
	return duration_ms > 0 && duration_ms <= HES_AW_DURATION_MAX_MS;
}

bool hes_aw8693x_supply_valid(uint32_t vref, uint32_t boost_mv)
{
	return vref <= HES_AW_VREF_MAX && boost_mv <= HES_AW_BOOST_MAX_MV;
}

bool hes_aw8693x_schedule(uint32_t channel_mask, uint32_t waveform_id, uint32_t gain,
                         uint32_t duration_ms, struct hes_aw_schedule *out)
{
	if (!out)
		return false;
	*out = (struct hes_aw_schedule){0};
	if (!channel_mask || (channel_mask & ~(HES_AW_RIGHT | HES_AW_LEFT)) ||
	    waveform_id > HES_AW_DECAY || !gain || gain > HES_AW_GAIN_MAX ||
	    !hes_aw8693x_duration_valid(duration_ms))
		return false;
	struct hes_aw_wave wave = {
		.mode = HES_AW_RTP, .gain = gain, .duration_ms = duration_ms,
		.samples = duration_ms * (HES_AW_SAMPLE_RATE_HZ / 1000U),
		.plays = 1, .content_verified = true
	};
	if (!hes_aw8693x_wave_valid(&wave))
		return false;
	*out = (struct hes_aw_schedule){channel_mask, waveform_id, wave};
	return true;
}

bool hes_aw8693x_wave_valid(const struct hes_aw_wave *wave)
{
	if (!wave || !wave->content_verified || !wave->samples || !wave->gain ||
	    !hes_aw8693x_duration_valid(wave->duration_ms))
		return false;

	if (wave->mode == HES_AW_RAM) {
		if (!wave->wave_id || wave->wave_id > 127U ||
		    !wave->plays || wave->plays > HES_AW_RAM_MAX_PLAYS)
			return false;
	} else if (wave->mode != HES_AW_RTP || wave->wave_id || wave->plays != 1U) {
		return false;
	}

	/* The descriptor cannot hide a long waveform behind a short timeout. */
	uint64_t total = (uint64_t)wave->samples * wave->plays;
	return (total * 1000U + HES_AW_SAMPLE_RATE_HZ - 1U) / HES_AW_SAMPLE_RATE_HZ ==
	       wave->duration_ms;
}

struct hes_aw_status hes_aw8693x_decode_status(uint8_t bits)
{
	return (struct hes_aw_status){
		.faults = (uint8_t)(bits & 0xE6U),
		.done = (bits & 0x01U) != 0,
		.over_temp = (bits & 0x02U) != 0,
		.over_current = (bits & 0x04U) != 0,
		.fifo_almost_full = (bits & 0x08U) != 0,
		.fifo_almost_empty = (bits & 0x10U) != 0,
		.under_voltage = (bits & 0x20U) != 0,
		.possible_boost_ov = (bits & 0x40U) != 0,
		.possible_boost_short = (bits & 0x80U) != 0
	};
}

static void build_start(const struct hes_aw_wave *wave, struct hes_aw_plan *plan)
{
	struct hes_aw_write *w = plan->writes;
	w[0] = (struct hes_aw_write){ HES_AW_PLAYCFG2, 0xFF, hes_aw8693x_clamp_gain(wave->gain) };
	size_t n = 1;
	if (wave->mode == HES_AW_RAM) {
		uint8_t loops = (uint8_t)((wave->plays - 1U) << 4);
		w[n++] = (struct hes_aw_write){ HES_AW_WAVCFG1, 0xFF, (uint8_t)wave->wave_id };
		w[n++] = (struct hes_aw_write){ HES_AW_WAVCFG2, 0xFF, 0 }; /* end */
		w[n++] = (struct hes_aw_write){ HES_AW_WAVCFG9, 0xFF, loops };
		w[n++] = (struct hes_aw_write){ HES_AW_WAVCFG13, 0x0F, 0 }; /* no main loop */
	}
	uint8_t mode = wave->mode == HES_AW_RTP ? 1U : 0U;
	w[n++] = (struct hes_aw_write){ HES_AW_PLAYCFG3, 0x03, mode };
	w[n++] = (struct hes_aw_write){ HES_AW_PLAYCFG4, 0xFF, 1 };
	plan->count = n;
	plan->next = wave->mode;
}

static void build_stop(struct hes_aw_plan *plan, bool latch_fault)
{
	/* AW8693x two-step stop. Never trigger if mode 3 did not read back. */
	plan->writes[0] = (struct hes_aw_write){ HES_AW_PLAYCFG3, 0x03, 3 };
	plan->writes[1] = (struct hes_aw_write){ HES_AW_PLAYCFG4, 0xFF, 1 };
	plan->count = 2;
	plan->next = latch_fault ? HES_AW_FAULT : HES_AW_STOPPING;
}

bool hes_aw8693x_plan(enum hes_aw_state state, enum hes_aw_action action,
                      const struct hes_aw_snapshot *s,
                      const struct hes_aw_wave *wave, struct hes_aw_plan *out)
{
	if (!out)
		return false;
	*out = (struct hes_aw_plan){0};
	if (!s || s->bus != HES_AW_BUS ||
	    (s->addr != HES_AW_RIGHT_ADDR && s->addr != HES_AW_LEFT_ADDR) ||
	    !hes_aw8693x_chip_id_valid(s->chip_id) || !s->stop_verified ||
	    (unsigned)state > HES_AW_FAULT || ((action == HES_AW_PLAY) != (wave != NULL)))
		return false;

	struct hes_aw_plan plan = { .bus = (uint8_t)s->bus, .addr = (uint8_t)s->addr, .next = state };
	struct hes_aw_status status = hes_aw8693x_decode_status(s->sysst | s->sysint);
	uint8_t glb = s->glbrd5 & 0x0FU;
	/* Accept bypass only, with a bounded VREF even while bypassed. */
	bool qualified = s->drive_verified && s->playcfg1 <= HES_AW_VREF_MAX;
	bool fault = status.faults != 0 || state == HES_AW_FAULT;

	switch (action) {
	case HES_AW_ARM:
		if (state != HES_AW_STANDBY || glb || fault || !qualified)
			return false;
		plan.next = HES_AW_ACTIVE;
		break;
	case HES_AW_PLAY:
		if (state != HES_AW_ACTIVE || glb || fault || !qualified ||
		    !hes_aw8693x_wave_valid(wave))
			return false;
		build_start(wave, &plan);
		break;
	case HES_AW_STOP:
	case HES_AW_ABORT:
		build_stop(&plan, fault || action == HES_AW_ABORT);
		break;
	case HES_AW_OBSERVE:
		if (state == HES_AW_ACTIVE || state == HES_AW_RAM || state == HES_AW_RTP)
			fault = fault || !qualified;
		if (glb && state != HES_AW_STOPPING &&
		    !(state == HES_AW_RAM && glb == 7U) && !(state == HES_AW_RTP && glb == 8U))
			fault = true;
		if (fault) {
			plan.next = HES_AW_FAULT;
			if (glb)
				build_stop(&plan, true);
		} else if (!glb && state != HES_AW_ACTIVE) {
			plan.next = HES_AW_STANDBY;
		} else if (glb && status.done && state != HES_AW_STOPPING) {
			build_stop(&plan, false);
		}
		break;
	case HES_AW_RECOVER:
		if (state != HES_AW_FAULT || glb || status.faults)
			return false;
		plan.next = HES_AW_STANDBY;
		break;
	default:
		return false;
	}
	*out = plan;
	return true;
}
