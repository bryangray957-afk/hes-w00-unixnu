/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#ifndef HES_FAN_TRIAL_PROTO_H
#define HES_FAN_TRIAL_PROTO_H
#include "HesFanHwProto.h"

#ifdef __cplusplus
extern "C" {
#endif

/* One opt-in transaction window per boot, never the automatic fan curve.
 * The caller serializes gate access with every actual write, and starts an
 * independent shutdown worker before opening this gate. These are software
 * deadlines: scheduling or a wedged bus can delay physical shutdown. */
#define HES_FAN_TRIAL_PCT         30U
#define HES_FAN_TRIAL_COUNT       19U
#define HES_FAN_TRIAL_RUN_MS      5000U
#define HES_FAN_TRIAL_BACKUP_MS   7000U
struct hes_fan_trial_profile {
	uint32_t pct, count, run_ms, backup_ms;
};
/* Only these two fixed profiles exist; arbitrary duty/time overrides do not. */
const struct hes_fan_trial_profile *hes_fan_trial_profile_for_pct(uint32_t pct);
struct hes_fan_trial_gate {
	uint64_t started_ms;
	uint32_t pct;
	bool used;
	bool closed;
	bool reference_gpio;
};
bool hes_fan_trial_begin(struct hes_fan_trial_gate *gate, uint64_t now_ms);
bool hes_fan_trial_begin_for_pct(struct hes_fan_trial_gate *gate, uint64_t now_ms, uint32_t pct);
bool hes_fan_trial_begin_reference(struct hes_fan_trial_gate *gate, uint64_t now_ms, uint32_t pct);
void hes_fan_trial_close(struct hes_fan_trial_gate *gate);
bool hes_fan_trial_due(const struct hes_fan_trial_gate *gate, uint64_t now_ms, uint32_t delay_ms);
bool hes_fan_trial_write_allowed(struct hes_fan_trial_gate *gate, uint64_t now_ms,
                                 enum hes_fan_hw_block block, uint8_t reg,
                                 uint16_t value, unsigned bytes);

#ifdef __cplusplus
}
#endif
#endif
