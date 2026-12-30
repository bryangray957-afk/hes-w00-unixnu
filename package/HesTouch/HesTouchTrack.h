/* SPDX-License-Identifier: BSD-2-Clause-Patent */
/*
 * Honor WIN Tablet (HES-W00 / HNHES-Q, SM8850P) touchscreen (THESCI1500)
 * freestanding C11 baseline tracker, centroid decoder, and 10-finger ID state.
 */
#ifndef HES_TOUCH_TRACK_H
#define HES_TOUCH_TRACK_H

#include <stdbool.h>
#include <stdint.h>

#include "HesTouchProto.h"

#ifdef __cplusplus
extern "C" {
#endif

#define HES_TOUCH_TRACK_SETTLE_FRAMES   4U
#define HES_TOUCH_TRACK_CONFIRM_SCANS   2U
#define HES_TOUCH_TRACK_ENTER_THRESH    65U
#define HES_TOUCH_TRACK_STAY_THRESH     40U
#define HES_TOUCH_TRACK_SELF_THRESH     40U
#define HES_TOUCH_TRACK_BASE_FRAMES     8U

struct hes_touch_track_slot {
	bool     active;
	uint8_t  id;
	uint8_t  age;
	uint16_t x;
	uint16_t y;
	uint32_t peak;
};

struct hes_touch_tracker {
	uint32_t baseline[HES_TOUCH_CELLS];          /* fixed-point Q8 unsigned baseline */
	uint32_t self_base[HES_TOUCH_SELF_LINES];    /* fixed-point Q8 unsigned self-cap baseline */
	struct hes_touch_track_slot slots[HES_TOUCH_CONTACTS];
	unsigned base_samples;
	unsigned quiet_frames;
	bool     baseline_ready;
	bool     self_ready;
	bool     paused;
};

void hes_touch_track_init(struct hes_touch_tracker *t);
void hes_touch_track_reset_contacts(struct hes_touch_tracker *t);
void hes_touch_track_set_paused(struct hes_touch_tracker *t, bool paused);
bool hes_touch_track_settled(const struct hes_touch_tracker *t);
bool hes_touch_track_step(struct hes_touch_tracker *t,
                          const struct hes_touch_frame *frame,
                          bool *any_present,
                          struct hes_touch_contacts *out);

#ifdef __cplusplus
}
#endif

#endif /* HES_TOUCH_TRACK_H */
