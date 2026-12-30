/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#include "HesFs192xProbe.h"
#include "HesAudioHapticsHw.h"

bool hes_fs192x_is_safe_readonly_reg(uint32_t reg)
{
	return reg == HES_FS192X_DEVID || reg == HES_FS192X_REVID ||
	       reg == HES_FS192X_STATUS;
}

bool hes_fs192x_allow_read(uint32_t bus, uint32_t addr, uint32_t reg, size_t length)
{
	return bus == HES_FS_BUS && (addr == HES_FS_CH1_ADDR || addr == HES_FS_CH2_ADDR) &&
	       length == 2U && hes_fs192x_is_safe_readonly_reg(reg);
}

bool hes_fs192x_decode_read(uint32_t bus, uint32_t addr, uint32_t reg,
                            const uint8_t *bytes, size_t length,
                            struct hes_fs192x_reading *out)
{
	if (!bytes || !out || !hes_fs192x_allow_read(bus, addr, reg, length))
		return false;

	uint16_t word = (uint16_t)(((uint16_t)bytes[0] << 8) | bytes[1]);
	/* Reject obvious stuck-bus IDs. An accepted word is still unidentified. */
	if (reg == HES_FS192X_DEVID && (word == 0 || word == UINT16_MAX))
		return false;

	out->reg = (enum hes_fs192x_reg)reg;
	out->value = word;
	return true;
}

struct hes_fs192x_status hes_fs192x_decode_status(uint16_t raw)
{
	return (struct hes_fs192x_status){
		.raw = raw,
		.unclassified = (uint16_t)(raw & ~0x4F7FU),
		.boost_ov = (raw & 0x0001U) != 0,
		.pll = (raw & 0x0002U) != 0,
		.over_temp = (raw & 0x0004U) != 0,
		.over_voltage = (raw & 0x0008U) != 0,
		.uvlo = (raw & 0x0010U) != 0,
		.over_current = (raw & 0x0020U) != 0,
		.clock = (raw & 0x0040U) != 0,
		.temp_warning = (raw & 0x0100U) != 0,
		.bops = (raw & 0x0200U) != 0,
		.bolds = (raw & 0x0400U) != 0,
		.inds = (raw & 0x0800U) != 0,
		.vddps = (raw & 0x4000U) != 0
	};
}
