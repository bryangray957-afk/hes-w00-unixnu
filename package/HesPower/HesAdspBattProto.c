/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#include "HesAdspBattProto.h"

static uint32_t read_le32(const uint8_t *p)
{
	return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
	       ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static int32_t read_signed_le32(const uint8_t *p)
{
	const uint32_t word = read_le32(p);
	/* Convert negative words without an out-of-range signed cast. */
	return word <= INT32_MAX ? (int32_t)word : -1 - (int32_t)(UINT32_MAX - word);
}

bool hes_adsp_batt_valid(const struct hes_adsp_batt *sample, uint64_t now_ms)
{
	if (!sample || !sample->sampled_ms || sample->sampled_ms > now_ms ||
	    now_ms - sample->sampled_ms >= HES_ADSP_BATT_MAX_AGE_MS)
		return false;

	/* Range checks exclude raw 5000/2700. Conservatively reject that
	 * placeholder even if a producer already converted it to % and dC. */
	if (sample->capacity == 50 && sample->temp_dc == 270)
		return false;
	return sample->capacity >= 0 && sample->capacity <= 100 &&
	       sample->temp_dc >= -200 && sample->temp_dc <= 850 &&
	       sample->voltage_uv >= 2500000 && sample->voltage_uv <= 4650000 &&
	       sample->current_ua >= -HES_ADSP_BATT_MAX_UA &&
	       sample->current_ua <= HES_ADSP_BATT_MAX_UA;
}

bool hes_adsp_batt_decode(const uint8_t *src, size_t size, uint64_t now_ms,
                          struct hes_adsp_batt *out)
{
	if (!src || !out || size != HES_ADSP_BATT_FRAME_BYTES)
		return false;
	const struct hes_adsp_batt sample = {
		.capacity = read_signed_le32(src),
		.temp_dc = read_signed_le32(src + 4),
		.voltage_uv = read_signed_le32(src + 8),
		.current_ua = read_signed_le32(src + 12),
		.sampled_ms = read_le32(src + 16) | ((uint64_t)read_le32(src + 20) << 32)
	};
	if (!hes_adsp_batt_valid(&sample, now_ms))
		return false;
	*out = sample;
	return true;
}
