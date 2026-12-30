/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#ifndef HES_FAN_PROTO_H
#define HES_FAN_PROTO_H

#include <stdbool.h>
#include <stdint.h>
#include "HesPowerHw.h"

#ifdef __cplusplus
extern "C" {
#endif

enum hes_fan_sensor_status {
	HES_FAN_SENSOR_INVALID = 0,
	HES_FAN_SENSOR_OK,
	HES_FAN_SENSOR_ERROR
};

struct hes_fan_thermal {
	enum hes_fan_sensor_status status;
	int32_t hottest_mc;
	uint64_t sampled_ms; /* monotonic time of the oldest reading in the sweep */
};

struct hes_fan_tach {
	uint32_t pulses;
	uint32_t window_ms;
	uint32_t pulses_per_rev; /* measured externally, no default */
	uint64_t end_ms;
};

enum hes_fan_tach_status {
	HES_FAN_TACH_IDLE = 0,
	HES_FAN_TACH_OK,
	HES_FAN_TACH_STALL,
	HES_FAN_TACH_FAULT
};

/* Zero once before the first step. Preserve across calls, including errors. */
struct hes_fan_state {
	uint32_t duty_pct;
	bool thermal_fault;
	enum hes_fan_tach_status tach_status;
	uint32_t rpm; /* meaningful for OK and STALL */
};

/* Active duty only. Even zero or negative requests clamp to the running floor. */
uint32_t hes_fan_clamp_pwm(int32_t requested_pct);

/* False for invalid divisors or overflow. Zero pulses is a valid stopped rotor. */
bool hes_fan_rpm(uint32_t pulses, uint32_t window_ms, uint32_t pulses_per_rev, uint32_t *rpm);

/* Sole duty decision. Pass NULL for unavailable data. Tach is required when
 * the preceding command was nonzero. Zero return explicitly authorizes off. */
uint32_t hes_fan_step(struct hes_fan_state *state, uint64_t now_ms,
                      const struct hes_fan_thermal *thermal, const struct hes_fan_tach *tach);

#ifdef __cplusplus
}
#endif
#endif
