/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#ifndef HES_FAN_HW_PROTO_H
#define HES_FAN_HW_PROTO_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* HES-W00 candidate only: host-tested; Board writes require a separate opt-in
 * one-shot gate. Automatic type13 fan policy remains disconnected.
 * Callbacks must provide exclusive access, bounded I/O, and real readback.
 * Identification is evidence of layout, never permission to drive hardware. */
enum hes_fan_hw_block {
	HES_FAN_HW_PWM = 0,
	HES_FAN_HW_PWM_GPIO,
	HES_FAN_HW_FG_GPIO,
	HES_FAN_HW_POWER_GPIO,
	HES_FAN_HW_BLOCKS
};

struct hes_fan_hw_identity {
	uint8_t type;
	uint8_t subtype;
	uint32_t owner;
};

struct hes_fan_hw_io {
	void *ctx;
	int (*owner)(void *, enum hes_fan_hw_block, uint32_t *);
	int (*read8)(void *, enum hes_fan_hw_block, uint8_t, uint8_t *);
	int (*write8)(void *, enum hes_fan_hw_block, uint8_t, uint8_t);
	/* One contiguous little-endian two-byte transfer, not two byte writes. */
	int (*write16le)(void *, enum hes_fan_hw_block, uint8_t, uint16_t);
};

enum hes_fan_hw_output {
	/* Register readback only; these values do not assert measured rotation. */
	HES_FAN_HW_UNKNOWN = 0,
	HES_FAN_HW_STOPPED,
	HES_FAN_HW_RUNNING
};

struct hes_fan_hw_state {
	bool prepared;
	bool faulted; /* An I/O failure requires an explicit prepare, never auto-retry. */
	enum hes_fan_hw_output output;
	uint32_t requested_pct; /* Valid only after a successful apply. */
	int error;
	int recovery_error; /* Kept separately from the original failure. */
};

bool hes_fan_hw_endpoint(enum hes_fan_hw_block block, uint32_t *bus, uint32_t *ppid);
bool hes_fan_hw_identity_matches(const struct hes_fan_hw_identity ids[HES_FAN_HW_BLOCKS]);
/* Floor(requested period*duty*clock/divider), saturated to the 6-bit range.
 * 29/30/63% -> 18/19/40 match stock snapshots; other duties are unmeasured. */
bool hes_fan_hw_candidate_count(uint32_t pct, uint8_t *count);
int hes_fan_hw_candidate_prepare(const struct hes_fan_hw_io *io, struct hes_fan_hw_state *state);
int hes_fan_hw_candidate_apply(const struct hes_fan_hw_io *io, struct hes_fan_hw_state *state,
                              uint32_t pct);

/* Independent shutdown: a fault in FG or one output must not prevent an
 * attempt to stop the other verified outputs. No configuration or enable
 * writes are issued. All fields require real readback before STOPPED. */
#define HES_FAN_STOP_POWER       0x01U
#define HES_FAN_STOP_PWM_GPIO    0x02U
#define HES_FAN_STOP_PWM         0x04U
#define HES_FAN_STOP_GLITCH      0x08U
#define HES_FAN_STOP_ALL         0x0FU
struct hes_fan_hw_stop_result {
	uint32_t verified;
	int error;
	enum hes_fan_hw_output output;
};
int hes_fan_hw_stop(const struct hes_fan_hw_io *io, struct hes_fan_hw_stop_result *result);

#ifdef __cplusplus
}
#endif
#endif
