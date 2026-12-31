/* SPDX-License-Identifier: BSD-2-Clause-Patent */
/*
 * Clean-room HID Consumer and System Control protocol and debounce logic for
 * HES-W00 physical buttons (Vol+ TLMM GPIO101, Vol-/Power PMK8850 PON 0x013).
 */
#ifndef HES_BUTTONS_PROTO_H
#define HES_BUTTONS_PROTO_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define HES_BTN_REPORT_ID         2U
#define HES_BTN_REPORT_BYTES      2U
#define HES_BTN_SLEEP_REPORT_ID   3U
#define HES_BTN_SLEEP_REPORT_BYTES 2U
#define HES_BTN_DESCRIPTOR_BYTES  60U

#define HES_BTN_MENU              0x01U
#define HES_BTN_POWER             0x02U
#define HES_BTN_VOL_UP            0x04U
#define HES_BTN_VOL_DOWN          0x08U
#define HES_BTN_ALL_MASK          0x0FU

#define HES_BTN_DEBOUNCE_SAMPLES  2U

#define HES_BTN_VOLUP_GPIO        101U
#define HES_BTN_PON_PWR_BIT       0x80U
#define HES_BTN_PON_RESIN_BIT     0x40U

struct hes_buttons_state {
	uint8_t stable_mask;
	uint8_t last_reported;
	uint8_t count[4];
	bool    suppress_power;
};

/* Writes the Consumer Control and System Control descriptor. Returns 0 if cap is too small. */
size_t hes_buttons_build_descriptor(uint8_t *dst, size_t cap);

/* Decodes raw TLMM GPIO101 IO (active-low bit 0) and PMK8850 PON RT_STS (0x10). */
uint8_t hes_buttons_decode_raw(uint32_t volup_io, uint8_t pon_rt, bool pon_valid);

/*
 * Advances per-button debounce and dark-panel Power wake interception.
 * When panel_dark is true and debounced Power rises 0->1, *wake_out is set and
 * Power is suppressed from *report_mask_out until debounced Power returns to 0.
 */
void hes_buttons_step(struct hes_buttons_state *st, uint8_t raw_mask, bool panel_dark,
                      uint8_t *report_mask_out, bool *changed_out, bool *wake_out);

#ifdef __cplusplus
}
#endif

#endif /* HES_BUTTONS_PROTO_H */
