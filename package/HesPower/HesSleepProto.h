/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#ifndef HES_SLEEP_PROTO_H
#define HES_SLEEP_PROTO_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define HES_SLEEP_WAKE_POWER     (1U << 0)
#define HES_SLEEP_WAKE_VOL_UP    (1U << 1)
#define HES_SLEEP_KAANAPALI_SS3  0x0200c354U

struct hes_sleep_key {
	bool initialized;
	bool pressed;
	bool pending;
};

struct hes_sleep_keys {
	struct hes_sleep_key power;
	struct hes_sleep_key vol_up;
};

/* Zero at each sleep entry and sample once to establish the initial levels.
 * Each key needs two consecutive samples to change its debounced state.
 * Invalid PON reads interrupt a transition without synthesizing a release. */
uint32_t hes_sleep_keys_sample(struct hes_sleep_keys *keys, uint8_t pon_rt, bool pon_valid,
                               uint8_t kpdpwr_mask, uint32_t gpio101_io);

/* False means refuse entry or wake immediately if already sleeping. */
bool hes_sleep_thermal_ok(int32_t hottest_dc, bool thermal_fault);

struct hes_sleep_fan_target {
	uint32_t duty_pct;
	bool enabled;
};

struct hes_sleep_fan {
	struct hes_sleep_fan_target saved;
	bool parked;
};

/* Zero state before first use. Prepare updates the caller's target in place
 * only on success. Restore consumes the saved target exactly once. */
bool hes_sleep_fan_prepare(struct hes_sleep_fan *state, struct hes_sleep_fan_target *target,
                           int32_t hottest_dc, bool thermal_fault);
bool hes_sleep_fan_restore(struct hes_sleep_fan *state, struct hes_sleep_fan_target *target);

bool hes_sleep_ss3_ready(uint32_t state, int32_t osi_rc, uint64_t deadline,
                         bool has_board_tick, uint32_t off_failures);

#ifdef __cplusplus
}
#endif
#endif
