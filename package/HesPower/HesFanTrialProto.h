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
struct hes_fan_trial_gate {
	uint64_t started_ms;
	bool used;
	bool closed;
};
bool hes_fan_trial_begin(struct hes_fan_trial_gate *gate, uint64_t now_ms);
void hes_fan_trial_close(struct hes_fan_trial_gate *gate);
bool hes_fan_trial_due(const struct hes_fan_trial_gate *gate, uint64_t now_ms, uint32_t delay_ms);
bool hes_fan_trial_write_allowed(struct hes_fan_trial_gate *gate, uint64_t now_ms,
                                 enum hes_fan_hw_block block, uint8_t reg,
                                 uint16_t value, unsigned bytes);

#ifdef __cplusplus
}
#endif
#endif
