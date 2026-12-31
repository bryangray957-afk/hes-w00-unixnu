/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#ifndef HES_ADSP_BATT_PROTO_H
#define HES_ADSP_BATT_PROTO_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Honor adsp_battery, BXCZGA_10000_4530 (1S Li-HV, 10000 mAh, 4530 mV).
 * Clean-room normalized record, independent of the DSP transport. Four
 * signed little-endian 32-bit measurements in the order below, followed
 * by the acquisition time as an unsigned little-endian 64-bit word. */
#define HES_ADSP_BATT_FRAME_BYTES 24U
#define HES_ADSP_BATT_MAX_AGE_MS  15000U
#define HES_ADSP_BATT_MAX_UA      30000000

struct hes_adsp_batt {
	int32_t capacity;    /* whole percent */
	int32_t temp_dc;     /* tenths of a degree Celsius */
	int32_t voltage_uv;
	int32_t current_ua;  /* preserve source polarity */
	uint64_t sampled_ms; /* same monotonic clock as now_ms, zero is unset */
};

bool hes_adsp_batt_valid(const struct hes_adsp_batt *sample, uint64_t now_ms);

/* Exactly one record, possibly unaligned. On false leave out untouched so
 * the caller can use an independently validated OCV estimate instead. */
bool hes_adsp_batt_decode(const uint8_t *src, size_t size, uint64_t now_ms,
                          struct hes_adsp_batt *out);

#ifdef __cplusplus
}
#endif
#endif
