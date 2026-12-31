/* SPDX-License-Identifier: BSD-2-Clause-Patent */
/*
 * Clean-room freestanding protocol layer for Qualcomm SPMI PMIC Arbiter v7/v8,
 * PMIC GPIO LV/MV, and PMIC LPG/PWM helpers. Zero kernel headers or MMIO.
 */
#ifndef HES_SPMI_PROTO_H
#define HES_SPMI_PROTO_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "HesSpmiHw.h"

#ifdef __cplusplus
extern "C" {
#endif

/* POSIX-compatible negative return codes used across freestanding host/kernel builds. */
#define HES_SPMI_OK         0
#define HES_SPMI_ENOENT     (-2)
#define HES_SPMI_EIO        (-5)
#define HES_SPMI_EACCES     (-13)
#define HES_SPMI_EINVAL     (-22)
#define HES_SPMI_ERANGE     (-34)
#define HES_SPMI_ETIMEDOUT  (-110)

enum hes_spmi_region {
	HES_SPMI_RGN_CORE = 0,
	HES_SPMI_RGN_MAP,
	HES_SPMI_RGN_OWNER0,
	HES_SPMI_RGN_OWNER1,
	HES_SPMI_RGN_OBSRVR,
	HES_SPMI_RGN_CHNLS,
};

struct hes_spmi_mmio {
	void *ctx;
	uint32_t (*read32)(void *ctx, enum hes_spmi_region rgn, uint32_t off);
	void (*write32)(void *ctx, enum hes_spmi_region rgn, uint32_t off, uint32_t val);
};

struct hes_spmi_info {
	uint32_t version;
	uint32_t bus0_count;
	uint32_t bus1_count;
	uint32_t obs_stride;
	uint32_t rw_stride;
	uint32_t ppid_mask;
	bool     is_v8;
};

struct hes_spmi_channel {
	uint32_t apid;
	uint32_t local_apid;
	uint32_t owner;
};

struct hes_spmi_reg_write {
	uint8_t reg;
	uint8_t value;
};

int hes_spmi_probe(const struct hes_spmi_mmio *io, struct hes_spmi_info *out);

int hes_spmi_find_channel(const struct hes_spmi_mmio *io,
                          const struct hes_spmi_info *info,
                          uint32_t bus, uint32_t ppid, bool require_ee0,
                          struct hes_spmi_channel *out);

/* Recheck a cached APID against the current map and owner registers, without
 * silently choosing another channel. The caller must serialize with I/O. */
int hes_spmi_check_channel(const struct hes_spmi_mmio *io,
                           const struct hes_spmi_info *info,
                           uint32_t bus, uint32_t ppid, uint32_t apid,
                           bool require_ee0, struct hes_spmi_channel *out);

int hes_spmi_obs_read8(const struct hes_spmi_mmio *io,
                       const struct hes_spmi_info *info,
                       uint32_t apid, uint8_t reg, uint8_t *val_out);

int hes_spmi_chnl_read8(const struct hes_spmi_mmio *io,
                        const struct hes_spmi_info *info,
                        uint32_t apid, uint8_t reg, uint8_t *val_out);

int hes_spmi_chnl_write8(const struct hes_spmi_mmio *io,
                         const struct hes_spmi_info *info,
                         uint32_t apid, uint8_t reg, uint8_t val);

/* Exactly one two-byte EXT_WRITEL transaction, low byte at reg. Reject
 * reg=0xFF before any I/O; a transfer must not cross its peripheral.
 * The caller serializes WDATA/CMD/status and verifies EE0 and identity. */
int hes_spmi_chnl_write16le(const struct hes_spmi_mmio *io,
                            const struct hes_spmi_info *info,
                            uint32_t apid, uint8_t reg, uint16_t val);

int hes_spmi_verify_channel_identity(const struct hes_spmi_mmio *io,
                                     const struct hes_spmi_info *info,
                                     uint32_t apid,
                                     uint8_t *type_out, uint8_t *subtype_out);

bool hes_pmic_gpio_is_valid(uint8_t type, uint8_t subtype);
bool hes_pmic_gpio_input_high(uint8_t status1);
size_t hes_pmic_gpio_build_output(uint8_t vin, uint8_t drv, bool high,
                                  struct hes_spmi_reg_write *out, size_t cap);
size_t hes_pmic_gpio_build_alt_func(uint8_t vin, uint8_t drv, uint8_t alt_src,
                                    struct hes_spmi_reg_write *out, size_t cap);

/* Readback only. A decoded clock never grants permission to program the PMIC. */
struct hes_fan_pwm_clock {
	uint32_t source_hz; /* zero means no identifiable source */
	uint8_t  selector;
	uint8_t  bits;
	uint8_t  prediv;
	uint8_t  exponent;
};

bool hes_fan_pwm_decode_clock(uint8_t type, uint8_t subtype, uint8_t size_clk,
                             uint8_t prediv_clk, struct hes_fan_pwm_clock *out);

bool hes_pmic_pwm_is_valid(uint8_t type, uint8_t subtype);
size_t hes_pmic_pwm_build_25khz(uint8_t type, uint8_t subtype, uint32_t duty_pct,
                                struct hes_spmi_reg_write *out, size_t cap);

#ifdef __cplusplus
}
#endif

#endif /* HES_SPMI_PROTO_H */
