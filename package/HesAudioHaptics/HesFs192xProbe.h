/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#ifndef HES_FS192X_PROBE_H
#define HES_FS192X_PROBE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Candidate FS19xx read map. One register per response, MSB first. */
enum hes_fs192x_reg {
	HES_FS192X_STATUS = 0x00,
	HES_FS192X_DEVID  = 0x03,
	HES_FS192X_REVID  = 0x04
};

/* These are sampled bit levels. Polarity on HES is unresolved. */
struct hes_fs192x_status {
	uint16_t raw;
	uint16_t unclassified;
	bool boost_ov;       /* BOVDS */
	bool pll;            /* PLLS */
	bool over_temp;      /* OTPDS */
	bool over_voltage;   /* OVDS */
	bool uvlo;           /* UVDS */
	bool over_current;   /* OCDS */
	bool clock;          /* CLKS */
	bool temp_warning;   /* OTWDS */
	bool bops;
	bool bolds;
	bool inds;
	bool vddps;
};

struct hes_fs192x_reading {
	enum hes_fs192x_reg reg;
	uint16_t value; /* Full DEVID, REVID or STATUS. No assumed HES family byte. */
};

/* Check before narrowing the selector or invoking any future read transport. */
bool hes_fs192x_is_safe_readonly_reg(uint32_t reg);
bool hes_fs192x_allow_read(uint32_t bus, uint32_t addr, uint32_t reg, size_t length);
bool hes_fs192x_decode_read(uint32_t bus, uint32_t addr, uint32_t reg,
                            const uint8_t *bytes, size_t length,
                            struct hes_fs192x_reading *out);
struct hes_fs192x_status hes_fs192x_decode_status(uint16_t raw);

#ifdef __cplusplus
}
#endif
#endif
