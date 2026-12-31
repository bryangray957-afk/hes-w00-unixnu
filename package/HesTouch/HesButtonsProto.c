/* SPDX-License-Identifier: BSD-2-Clause-Patent */
/*
 * Clean-room HID Consumer and System Control descriptor, raw input decoder, and
 * per-button debounce/wake state machine for HES-W00 physical buttons.
 */
#include "HesButtonsProto.h"

#include <string.h>

static const uint8_t kButtonsDesc[] = {
	0x05, 0x0C,       /* Usage Page (Consumer) */
	0x09, 0x01,       /* Usage (Consumer Control) */
	0xA1, 0x01,       /* Collection (Application) */
	0x85, HES_BTN_REPORT_ID, /* Report ID (2) */
	0x09, 0x40,       /*   Usage (Menu)             bit 0 */
	0x09, 0x30,       /*   Usage (Power)            bit 1 */
	0x09, 0xE9,       /*   Usage (Volume Increment) bit 2 */
	0x09, 0xEA,       /*   Usage (Volume Decrement) bit 3 */
	0x15, 0x00,       /*   Logical Minimum (0) */
	0x25, 0x01,       /*   Logical Maximum (1) */
	0x75, 0x01,       /*   Report Size (1) */
	0x95, 0x04,       /*   Report Count (4) */
	0x81, 0x02,       /*   Input (Data, Var, Abs) */
	0x75, 0x04,       /*   Report Size (4) */
	0x95, 0x01,       /*   Report Count (1) */
	0x81, 0x03,       /*   Input (Const, Var, Abs) */
	0xC0,             /* End Collection */

	0x05, 0x01,       /* Usage Page (Generic Desktop) */
	0x09, 0x80,       /* Usage (System Control) */
	0xA1, 0x01,       /* Collection (Application) */
	0x85, HES_BTN_SLEEP_REPORT_ID, /* Report ID (3) */
	0x09, 0x82,       /*   Usage (System Sleep) bit 0 */
	0x15, 0x00,       /*   Logical Minimum (0) */
	0x25, 0x01,       /*   Logical Maximum (1) */
	0x75, 0x01,       /*   Report Size (1) */
	0x95, 0x01,       /*   Report Count (1) */
	0x81, 0x02,       /*   Input (Data, Var, Abs) */
	0x75, 0x07,       /*   Report Size (7) */
	0x95, 0x01,       /*   Report Count (1) */
	0x81, 0x03,       /*   Input (Const, Var, Abs) */
	0xC0              /* End Collection */
};

_Static_assert(sizeof(kButtonsDesc) == HES_BTN_DESCRIPTOR_BYTES,
               "HES_BTN_DESCRIPTOR_BYTES must match buttons descriptor length");

size_t hes_buttons_build_descriptor(uint8_t *dst, size_t cap)
{
	if (!dst || cap < sizeof(kButtonsDesc))
		return 0U;
	memcpy(dst, kButtonsDesc, sizeof(kButtonsDesc));
	return sizeof(kButtonsDesc);
}

uint8_t hes_buttons_decode_raw(uint32_t volup_io, uint8_t pon_rt, bool pon_valid)
{
	uint8_t mask = 0U;
	if ((volup_io & 1U) == 0U)
		mask |= HES_BTN_VOL_UP;
	if (pon_valid) {
		if ((pon_rt & HES_BTN_PON_PWR_BIT) != 0U)
			mask |= HES_BTN_POWER;
		if ((pon_rt & HES_BTN_PON_RESIN_BIT) != 0U)
			mask |= HES_BTN_VOL_DOWN;
	}
	return mask;
}

void hes_buttons_step(struct hes_buttons_state *st, uint8_t raw_mask, bool panel_dark,
                      uint8_t *report_mask_out, bool *changed_out, bool *wake_out)
{
	if (report_mask_out)
		*report_mask_out = st ? st->last_reported : 0U;
	if (changed_out)
		*changed_out = false;
	if (wake_out)
		*wake_out = false;
	if (!st)
		return;

	const uint8_t clamped = raw_mask & HES_BTN_ALL_MASK;
	const uint8_t prev_stable = st->stable_mask;

	for (unsigned b = 0U; b < 4U; ++b) {
		const uint8_t bit = (uint8_t)(1U << b);
		const bool raw_on = (clamped & bit) != 0U;
		const bool stb_on = (st->stable_mask & bit) != 0U;
		if (raw_on == stb_on) {
			st->count[b] = 0U;
			continue;
		}
		if (++st->count[b] >= HES_BTN_DEBOUNCE_SAMPLES) {
			st->count[b] = 0U;
			if (raw_on)
				st->stable_mask |= bit;
			else
				st->stable_mask &= (uint8_t)~bit;
		}
	}

	const bool prev_pwr = (prev_stable & HES_BTN_POWER) != 0U;
	const bool now_pwr  = (st->stable_mask & HES_BTN_POWER) != 0U;
	bool wake = false;

	if (!now_pwr) {
		st->suppress_power = false;
	} else if (!prev_pwr && panel_dark) {
		st->suppress_power = true;
		wake = true;
	}

	const uint8_t effective = (uint8_t)(st->stable_mask & (st->suppress_power ? ~HES_BTN_POWER : 0xFFU));
	const bool changed = (effective != st->last_reported);
	st->last_reported = effective;

	if (report_mask_out)
		*report_mask_out = effective;
	if (changed_out)
		*changed_out = changed;
	if (wake_out)
		*wake_out = wake;
}
