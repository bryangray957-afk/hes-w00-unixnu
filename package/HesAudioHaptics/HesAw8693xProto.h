/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#ifndef HES_AW8693X_PROTO_H
#define HES_AW8693X_PROTO_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum hes_aw_reg {
	HES_AW_SYSST = 0x01,
	HES_AW_SYSINT = 0x02, /* read clears latched events */
	HES_AW_PLAYCFG1 = 0x06,
	HES_AW_PLAYCFG2 = 0x07,
	HES_AW_PLAYCFG3 = 0x08,
	HES_AW_PLAYCFG4 = 0x09,
	HES_AW_WAVCFG1 = 0x0A,
	HES_AW_WAVCFG2 = 0x0B,
	HES_AW_WAVCFG9 = 0x12,
	HES_AW_WAVCFG13 = 0x16,
	HES_AW_F0_H = 0x25,
	HES_AW_F0_L = 0x26,
	HES_AW_GLBRD5 = 0x3F,
	HES_AW_CHIPIDH = 0x57,
	HES_AW_CHIPIDL = 0x58
};

/* Decode SYSST or a saved SYSINT byte separately. Bits 7:6 are treated
 * as faults even where the public register description reserves them. */
struct hes_aw_status {
	uint8_t faults;
	bool done;
	bool over_temp;
	bool over_current;
	bool fifo_almost_full;
	bool fifo_almost_empty;
	bool under_voltage;
	bool possible_boost_ov;
	bool possible_boost_short;
};

struct hes_aw_calibration {
	int16_t error_decihz;
	int8_t steps;       /* signed estimate, 0.24% per step */
	uint8_t trim_code;  /* seven-bit two's complement, diagnostic only */
};

enum hes_aw_state {
	HES_AW_STANDBY,
	HES_AW_ACTIVE,      /* software armed, device still idle */
	HES_AW_RTP,
	HES_AW_RAM,
	HES_AW_STOPPING,
	HES_AW_FAULT
};

enum hes_aw_action {
	HES_AW_ARM,
	HES_AW_PLAY,
	HES_AW_STOP,
	HES_AW_OBSERVE,
	HES_AW_ABORT,       /* timeout or lost qualification */
	HES_AW_RECOVER
};

/* One unicast target, fresh readback. Keep separate records per motor. */
struct hes_aw_snapshot {
	uint32_t bus;
	uint32_t addr;
	uint32_t chip_id;   /* CHIPIDH followed by CHIPIDL */
	uint8_t sysst;
	uint8_t sysint;
	uint8_t glbrd5;
	uint8_t playcfg1;
	bool stop_verified; /* exact revision and no-play handshake qualified */
	bool drive_verified; /* actuator, rails, gain path, sample rate and watchdog */
};

struct hes_aw_wave {
	enum hes_aw_state mode; /* RAM or RTP */
	uint32_t gain;
	uint32_t duration_ms;   /* rounded up for all plays */
	uint32_t samples;       /* per play, mono, 24 kHz */
	uint32_t plays;         /* total, including first play */
	uint32_t wave_id;       /* 1..127 for RAM, zero for RTP */
	bool content_verified;  /* image/slot read back or bounded FIFO source ready */
};

/* Generated finite RTP only. Never select an inherited RAM slot. */
enum hes_aw_waveform { HES_AW_TRIANGLE, HES_AW_SOFT, HES_AW_DECAY };
#define HES_AW_RIGHT 1U
#define HES_AW_LEFT  2U

struct hes_aw_schedule {
	uint32_t channel_mask;
	uint32_t waveform_id;
	struct hes_aw_wave wave;
};

bool hes_aw8693x_supply_valid(uint32_t vref, uint32_t boost_mv);
bool hes_aw8693x_schedule(uint32_t channel_mask, uint32_t waveform_id, uint32_t gain,
                         uint32_t duration_ms, struct hes_aw_schedule *out);

/* Synchronous, thread context only. Mode 3 returns BSD errno, zero on success. */
int hes_haptics_trigger(uint32_t channel_mask, uint8_t waveform_id, uint8_t gain,
                        uint32_t duration_ms);

/* Masked assignments, not wire frames. Verify each non-trigger assignment
 * before proceeding. PLAYCFG4 is a direct trigger, never read-modify-write. */
struct hes_aw_write {
	uint8_t reg;
	uint8_t mask;
	uint8_t bits;
};

struct hes_aw_plan {
	uint8_t bus;
	uint8_t addr;
	enum hes_aw_state next;
	size_t count;
	struct hes_aw_write writes[7];
};

bool hes_aw8693x_chip_id_valid(uint32_t chip_id);
uint8_t hes_aw8693x_clamp_gain(uint32_t gain);
uint32_t hes_aw8693x_f0_decihz(uint16_t period);
bool hes_aw8693x_calibrate(uint32_t measured_decihz, struct hes_aw_calibration *out);
bool hes_aw8693x_duration_valid(uint32_t duration_ms);
bool hes_aw8693x_wave_valid(const struct hes_aw_wave *wave);
struct hes_aw_status hes_aw8693x_decode_status(uint8_t bits);

/* Supply wave only for PLAY. Failure clears the plan. Commit next only on
 * success and after all assignments succeed. OBSERVE may request a stop.
 * A fault stays latched until an explicit RECOVER with clean idle readback. */
bool hes_aw8693x_plan(enum hes_aw_state state, enum hes_aw_action action,
                      const struct hes_aw_snapshot *snapshot,
                      const struct hes_aw_wave *wave, struct hes_aw_plan *out);

#ifdef __cplusplus
}
#endif
#endif
