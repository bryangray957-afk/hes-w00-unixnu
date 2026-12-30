/* SPDX-License-Identifier: BSD-2-Clause-Patent */
/* THESCI1500 mutual-capacitance peak tracker with row/column median CMR. */
#include "HesTouchTrack.h"

#include <string.h>

void
hes_touch_track_init(struct hes_touch_tracker *t)
{
	memset(t, 0, sizeof(*t));
}

void
hes_touch_track_reset_contacts(struct hes_touch_tracker *t)
{
	memset(t->slots, 0, sizeof(t->slots));
	t->quiet_frames = 0;
}

void
hes_touch_track_set_paused(struct hes_touch_tracker *t, bool paused)
{
	if (t->paused != paused) {
		t->paused = paused;
		hes_touch_track_reset_contacts(t);
	}
}

bool
hes_touch_track_settled(const struct hes_touch_tracker *t)
{
	return t->baseline_ready && !t->paused && t->quiet_frames >= HES_TOUCH_TRACK_SETTLE_FRAMES;
}

static uint32_t
sample(const uint8_t *data, unsigned i)
{
	return data[2 * i] | ((uint32_t)data[2 * i + 1] << 8);
}

static uint32_t
abs_u32(int32_t v)
{
	return v < 0 ? (uint32_t)(-(int64_t)v) : (uint32_t)v;
}

static int32_t
raw_delta(const uint8_t *data, const uint32_t *base, unsigned i)
{
	return (int32_t)sample(data, i) - (int32_t)(base[i] >> 8);
}

static int32_t
median_i32(int32_t *vals, unsigned n)
{
	for (unsigned i = 1; i < n; ++i) {
		int32_t key = vals[i];
		unsigned j = i;
		while (j > 0 && vals[j - 1] > key) {
			vals[j] = vals[j - 1];
			--j;
		}
		vals[j] = key;
	}
	return n ? vals[n / 2] : 0;
}

static void
compute_cmr(struct hes_touch_tracker *t, const uint8_t *data)
{
	int32_t line[HES_TOUCH_SELF_LINES];
	for (unsigned y = 0; y < HES_TOUCH_ROWS; ++y) {
		for (unsigned x = 0; x < HES_TOUCH_COLS; ++x)
			line[x] = raw_delta(data, t->baseline, x * HES_TOUCH_ROWS + y);
		t->row_bias[y] = median_i32(line, HES_TOUCH_COLS);
	}
	for (unsigned x = 0; x < HES_TOUCH_COLS; ++x) {
		for (unsigned y = 0; y < HES_TOUCH_ROWS; ++y)
			line[y] = raw_delta(data, t->baseline, x * HES_TOUCH_ROWS + y) - t->row_bias[y];
		t->col_bias[x] = median_i32(line, HES_TOUCH_ROWS);
	}
}

static uint32_t
signal_at(const struct hes_touch_tracker *t, const uint8_t *data, unsigned i)
{
	unsigned col = i / HES_TOUCH_ROWS, row = i % HES_TOUCH_ROWS;
	int32_t corrected = raw_delta(data, t->baseline, i) - t->row_bias[row] - t->col_bias[col];
	return abs_u32(corrected);
}

static void
learn(uint32_t *base, const uint8_t *data, unsigned n, unsigned divisor)
{
	for (unsigned i = 0; i < n; ++i) {
		/* The sample and Q8 reference each occupy at most 24 bits. */
		int32_t old = (int32_t)base[i];
		int32_t delta = (int32_t)(sample(data, i) << 8) - old;
		base[i] = (uint32_t)(old + delta / (int32_t)divisor);
	}
}

static void
learn_mutual_quiet(struct hes_touch_tracker *t, const uint8_t *data)
{
	for (unsigned i = 0; i < HES_TOUCH_CELLS; ++i) {
		if (signal_at(t, data, i) > HES_TOUCH_TRACK_STAY_THRESH)
			continue;
		unsigned col = i / HES_TOUCH_ROWS, row = i % HES_TOUCH_ROWS;
		int32_t corrected = (int32_t)sample(data, i) - t->row_bias[row] - t->col_bias[col];
		if (corrected < 0)
			corrected = 0;
		else if (corrected > UINT16_MAX)
			corrected = UINT16_MAX;
		int32_t old = (int32_t)t->baseline[i];
		int32_t delta = (corrected << 8) - old;
		t->baseline[i] = (uint32_t)(old + delta / 64);
	}
}

/* Returns true when self-capacitance indicates a wide common-mode burst.
 * Self-cap never creates contacts and never vetoes normal localized touches. */
static bool
update_self_cap(struct hes_touch_tracker *t, const struct hes_touch_frame *frame)
{
	t->last_self_max = 0;
	t->last_self_changed = 0;
	if (!frame->self)
		return false;
	if (!t->self_ready) {
		if (!t->paused) {
			learn(t->self_base, frame->self, HES_TOUCH_SELF_LINES, t->self_samples + 1U);
			if (++t->self_samples >= HES_TOUCH_TRACK_BASE_FRAMES)
				t->self_ready = true;
		}
		return false;
	}
	int32_t delta[HES_TOUCH_SELF_LINES];
	int32_t sorted[HES_TOUCH_SELF_LINES];
	for (unsigned k = 0; k < HES_TOUCH_SELF_LINES; ++k) {
		delta[k] = raw_delta(frame->self, t->self_base, k);
		sorted[k] = delta[k];
	}
	int32_t bias = median_i32(sorted, HES_TOUCH_SELF_LINES);
	unsigned changed = 0;
	uint32_t maxd = 0;
	for (unsigned k = 0; k < HES_TOUCH_SELF_LINES; ++k) {
		uint32_t d = abs_u32(delta[k] - bias);
		if (d > maxd)
			maxd = d;
		if (d > HES_TOUCH_TRACK_SELF_THRESH) {
			++changed;
		} else if (!t->paused) {
			int32_t old = (int32_t)t->self_base[k];
			int32_t diff = (int32_t)(sample(frame->self, k) << 8) - old;
			t->self_base[k] = (uint32_t)(old + diff / 64);
		}
	}
	t->last_self_max = maxd;
	t->last_self_changed = changed;
	return changed > HES_TOUCH_TRACK_SELF_WIDE || abs_u32(bias) > HES_TOUCH_TRACK_SELF_BIAS;
}

struct peak {
	uint16_t x, y;
	uint32_t strength;
};

/* Use a bounded neighbourhood instead of allocating a second matrix on the
 * worker stack. Break ties by wire index so a flat pair produces one peak. */
static bool
centroid(const struct hes_touch_tracker *t, const uint8_t *data, unsigned index,
         uint32_t strength, struct peak *point)
{
	unsigned col = index / HES_TOUCH_ROWS, row = index % HES_TOUCH_ROWS;
	uint64_t sx = 0, sy = 0;
	uint32_t total = 0;
	for (unsigned x = col ? col - 1 : 0; x <= col + 1 && x < HES_TOUCH_COLS; ++x) {
		for (unsigned y = row ? row - 1 : 0; y <= row + 1 && y < HES_TOUCH_ROWS; ++y) {
			unsigned i = x * HES_TOUCH_ROWS + y;
			uint32_t weight = signal_at(t, data, i);
			if (weight > strength || (weight == strength && i < index))
				return false;
			sx += (2 * x + 1) * weight;
			sy += (2 * y + 1) * weight;
			total += weight;
		}
	}
	/* Keep half-cell offsets and fractional centroids through the final divide. */
	point->x = (uint16_t)(sx * (HES_TOUCH_X_MAX + 1U) / (2U * HES_TOUCH_COLS * total));
	point->y = (uint16_t)(sy * (HES_TOUCH_Y_MAX + 1U) / (2U * HES_TOUCH_ROWS * total));
	point->strength = strength;
	return true;
}

/* Do not link a new touch across the glass to an unrelated disappearing ID.
 * Three electrode pitches allow motion between consecutive scans. */
#define MATCH_RADIUS (3U * ((HES_TOUCH_Y_MAX + HES_TOUCH_ROWS) / HES_TOUCH_ROWS))

static uint32_t
distance_squared(const struct hes_touch_track_slot *slot, const struct peak *point)
{
	uint32_t dx = slot->x > point->x ? slot->x - point->x : point->x - slot->x;
	uint32_t dy = slot->y > point->y ? slot->y - point->y : point->y - slot->y;
	return dx * dx + dy * dy;
}

static bool
near_contact(const struct hes_touch_tracker *t, const struct peak *p)
{
	for (unsigned i = 0; i < HES_TOUCH_CONTACTS; ++i) {
		const struct hes_touch_track_slot *s = &t->slots[i];
		if (s->active && s->age >= HES_TOUCH_TRACK_CONFIRM_SCANS &&
		    distance_squared(s, p) <= MATCH_RADIUS * MATCH_RADIUS)
			return true;
	}
	return false;
}

static unsigned
find_peaks(struct hes_touch_tracker *t, const uint8_t *data, struct peak *peaks)
{
	unsigned count = 0;
	uint32_t maxd = 0;
	for (unsigned i = 0; i < HES_TOUCH_CELLS; ++i) {
		uint32_t strength = signal_at(t, data, i);
		if (strength > maxd)
			maxd = strength;
		struct peak p;
		if (strength < HES_TOUCH_TRACK_STAY_THRESH || !centroid(t, data, i, strength, &p))
			continue;
		if (strength < HES_TOUCH_TRACK_ENTER_THRESH && !near_contact(t, &p))
			continue;

		/* Retain the strongest ten local maxima, with stable tie ordering. */
		unsigned pos = count;
		while (pos && peaks[pos - 1].strength < strength) {
			if (pos < HES_TOUCH_CONTACTS)
				peaks[pos] = peaks[pos - 1];
			--pos;
		}
		if (pos < HES_TOUCH_CONTACTS) {
			peaks[pos] = p;
			if (count < HES_TOUCH_CONTACTS)
				++count;
		}
	}
	t->last_max_delta = maxd;
	return count;
}

static void
track_peaks(struct hes_touch_tracker *t, const struct peak *peaks, unsigned count,
            struct hes_touch_contacts *out)
{
	struct hes_touch_track_slot next[HES_TOUCH_CONTACTS] = { 0 };
	bool used[HES_TOUCH_CONTACTS] = { false };
	/* Match the nearest remaining pair first, independently of scan order
	 * and peak amplitude. A weak peak can only continue a confirmed slot. */
	for (;;) {
		unsigned slot = HES_TOUCH_CONTACTS, point = 0;
		uint32_t best = MATCH_RADIUS * MATCH_RADIUS + 1U;
		for (unsigned i = 0; i < HES_TOUCH_CONTACTS; ++i) {
			const struct hes_touch_track_slot *old = &t->slots[i];
			if (!old->active || next[i].active)
				continue;
			for (unsigned j = 0; j < count; ++j) {
				if (used[j] || (peaks[j].strength < HES_TOUCH_TRACK_ENTER_THRESH &&
				                old->age < HES_TOUCH_TRACK_CONFIRM_SCANS))
					continue;
				uint32_t d = distance_squared(old, &peaks[j]);
				if (d < best) {
					best = d;
					slot = i;
					point = j;
				}
			}
		}
		if (slot == HES_TOUCH_CONTACTS)
			break;
		used[point] = true;
		uint8_t age = t->slots[slot].age;
		if (age < UINT8_MAX)
			++age;
		next[slot] = (struct hes_touch_track_slot){
			true, (uint8_t)slot, age, peaks[point].x, peaks[point].y, peaks[point].strength
		};
	}

	/* Reserve continuing IDs before assigning provisional ones. */
	unsigned free_slot = 0;
	for (unsigned j = 0; j < count; ++j) {
		if (used[j] || peaks[j].strength < HES_TOUCH_TRACK_ENTER_THRESH)
			continue;
		while (free_slot < HES_TOUCH_CONTACTS && next[free_slot].active)
			++free_slot;
		if (free_slot == HES_TOUCH_CONTACTS)
			break;
		next[free_slot] = (struct hes_touch_track_slot){
			true, (uint8_t)free_slot, 1, peaks[j].x, peaks[j].y, peaks[j].strength
		};
	}
	memcpy(t->slots, next, sizeof(next));
	for (unsigned i = 0; i < HES_TOUCH_CONTACTS; ++i) {
		const struct hes_touch_track_slot *s = &next[i];
		if (s->active && s->age >= HES_TOUCH_TRACK_CONFIRM_SCANS)
			out->contact[out->count++] = (struct hes_touch_contact){ s->id, s->x, s->y };
	}
}

bool
hes_touch_track_step(struct hes_touch_tracker *t, const struct hes_touch_frame *frame,
                     bool *any_present, struct hes_touch_contacts *out)
{
	if (!t || !frame || !any_present || !out || !frame->mutual)
		return false;
	out->count = 0;
	*any_present = false;
	t->last_max_delta = 0;

	/* Unconditional 8-frame warmup: never let raw boot noise freeze calibration. */
	if (!t->baseline_ready) {
		memset(t->slots, 0, sizeof(t->slots));
		if (!t->paused) {
			learn(t->baseline, frame->mutual, HES_TOUCH_CELLS, t->base_samples + 1U);
			if (++t->base_samples >= HES_TOUCH_TRACK_BASE_FRAMES) {
				t->baseline_ready = true;
				t->quiet_frames = HES_TOUCH_TRACK_SETTLE_FRAMES;
			}
		}
		(void)update_self_cap(t, frame);
		return true;
	}

	compute_cmr(t, frame->mutual);
	bool wide_burst = update_self_cap(t, frame);
	struct peak peaks[HES_TOUCH_CONTACTS];
	unsigned count = find_peaks(t, frame->mutual, peaks);
	if (wide_burst) {
		hes_touch_track_reset_contacts(t);
		return true;
	}
	if (count == 0) {
		memset(t->slots, 0, sizeof(t->slots));
		if (!t->paused) {
			learn_mutual_quiet(t, frame->mutual);
			if (t->quiet_frames < ~0U)
				++t->quiet_frames;
		}
		return true;
	}

	/* Freeze mutual reference while any peak is present. */
	*any_present = true;
	t->quiet_frames = 0;
	track_peaks(t, peaks, count, out);
	return true;
}
