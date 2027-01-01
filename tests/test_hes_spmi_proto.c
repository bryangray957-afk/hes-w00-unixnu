/* SPDX-License-Identifier: BSD-2-Clause-Patent */
/* Host tests for the freestanding HES-W00 SPMI PMIC Arbiter v7/v8, GPIO, and LPG PWM code. */
#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "HesSpmiHw.h"
#include "HesSpmiProto.h"

struct fake_arb {
	uint32_t core[16];
	uint32_t map[HES_SPMI_CHNL_MAP_SIZE / 4U];
	uint32_t owner0[HES_SPMI_OWNER_SIZE / 4U];
	uint32_t owner1[HES_SPMI_OWNER_SIZE / 4U];
	uint8_t  obs_regs[8192][256];
	uint8_t  chnl_regs[2048][256];
	uint8_t  obs_rdata[8192];
	uint8_t  chnl_rdata[2048];
	uint32_t chnl_wdata[2048];
	uint32_t last_chnl_cmd;
	uint32_t wdata_writes;
	uint32_t obs_status_override;
	uint32_t chnl_status_override;
	uint32_t obs_timeout_polls;
	uint32_t obs_writes;
	uint32_t chnl_writes;
	uint32_t poll_calls;
	bool     force_timeout;
	bool     obs_err;
	bool     chnl_err;
};

static uint32_t fake_rd(void *ctx, enum hes_spmi_region rgn, uint32_t off)
{
	struct fake_arb *f = ctx;
	switch (rgn) {
	case HES_SPMI_RGN_CORE:
		assert((off & 3U) == 0U && off / 4U < 16U);
		return f->core[off / 4U];
	case HES_SPMI_RGN_MAP:
		assert((off & 3U) == 0U && off < HES_SPMI_CHNL_MAP_SIZE);
		return f->map[off / 4U];
	case HES_SPMI_RGN_OWNER0:
		assert((off & 3U) == 0U && off < HES_SPMI_OWNER_SIZE);
		return f->owner0[off / 4U];
	case HES_SPMI_RGN_OWNER1:
		assert((off & 3U) == 0U && off < HES_SPMI_OWNER_SIZE);
		return f->owner1[off / 4U];
	case HES_SPMI_RGN_OBSRVR: {
		const uint32_t apid = off / HES_SPMI_OBS_STRIDE_V8;
		const uint32_t reg = off % HES_SPMI_OBS_STRIDE_V8;
		assert(apid < 8192U);
		if (reg == HES_SPMI_REG_STATUS) {
			++f->poll_calls;
			if (f->force_timeout)
				return 0U;
			return f->obs_err ? (HES_SPMI_STATUS_DONE | 0x02U) : HES_SPMI_STATUS_DONE;
		}
		if (reg == HES_SPMI_REG_RDATA0)
			return f->obs_rdata[apid];
		assert(!"unexpected observer read");
		return 0U;
	}
	case HES_SPMI_RGN_CHNLS: {
		const uint32_t apid = off / HES_SPMI_RW_STRIDE_V8;
		const uint32_t reg = off % HES_SPMI_RW_STRIDE_V8;
		assert(apid < 2048U);
		if (reg == HES_SPMI_REG_STATUS) {
			++f->poll_calls;
			if (f->force_timeout)
				return 0U;
			return f->chnl_err ? (HES_SPMI_STATUS_DONE | 0x04U) : HES_SPMI_STATUS_DONE;
		}
		if (reg == HES_SPMI_REG_RDATA0)
			return f->chnl_rdata[apid];
		assert(!"unexpected channel read");
		return 0U;
	}
	}
	assert(!"bad region");
	return 0U;
}

static void fake_wr(void *ctx, enum hes_spmi_region rgn, uint32_t off, uint32_t val)
{
	struct fake_arb *f = ctx;
	if (rgn == HES_SPMI_RGN_OBSRVR) {
		const uint32_t apid = off / HES_SPMI_OBS_STRIDE_V8;
		const uint32_t reg = off % HES_SPMI_OBS_STRIDE_V8;
		assert(apid < 8192U && reg == HES_SPMI_REG_CMD);
		assert((val >> 27) == HES_SPMI_OPC_EXT_READL);
		const uint8_t pmic_reg = (uint8_t)((val >> 4) & 0xFFU);
		f->obs_rdata[apid] = f->obs_regs[apid][pmic_reg];
		++f->obs_writes;
		return;
	}
	if (rgn == HES_SPMI_RGN_CHNLS) {
		const uint32_t apid = off / HES_SPMI_RW_STRIDE_V8;
		const uint32_t reg = off % HES_SPMI_RW_STRIDE_V8;
		assert(apid < 2048U);
		if (reg == HES_SPMI_REG_WDATA0) {
			f->chnl_wdata[apid] = val;
			++f->wdata_writes;
			return;
		}
		assert(reg == HES_SPMI_REG_CMD);
		const uint32_t opc = val >> 27;
		const uint8_t pmic_reg = (uint8_t)((val >> 4) & 0xFFU);
		const unsigned count = (val & 7U) + 1U;
		f->last_chnl_cmd = val;
		if (opc == HES_SPMI_OPC_EXT_READL) {
			assert(count == 1U);
			f->chnl_rdata[apid] = f->chnl_regs[apid][pmic_reg];
		} else if (opc == HES_SPMI_OPC_EXT_WRITEL) {
			assert(count <= 2U && (unsigned)pmic_reg + count <= 256U);
			for (unsigned i = 0U; i < count; ++i) {
				const uint8_t byte = (uint8_t)(f->chnl_wdata[apid] >> (8U * i));
				f->chnl_regs[apid][pmic_reg + i] = byte;
				f->obs_regs[apid][pmic_reg + i] = byte;
			}
		} else {
			assert(!"unexpected opcode");
		}
		++f->chnl_writes;
		return;
	}
	assert(!"unexpected write region");
}

static struct fake_arb make_v8_arb(void)
{
	static struct fake_arb f;
	memset(&f, 0, sizeof(f));
	f.core[0] = 0x80000000U;
	f.core[1] = 10U; /* bus0 */
	f.core[2] = 6U;  /* bus1 */

	/* Bus 0 APIDs 0..9 */
	f.map[1] = HES_SPMI_PON_PPID;
	f.owner0[1] = 2U; /* non-EE0 duplicate */
	f.map[2] = HES_SPMI_PON_PPID;
	f.owner0[2] = 0U; /* EE0 preferred */
	f.obs_regs[2][HES_PMIC_REG_PERPH_TYPE] = 0x01U;
	f.obs_regs[2][HES_PMIC_REG_PERPH_SUBTYPE] = 0x04U;
	f.obs_regs[2][HES_PMIC_REG_INT_RT_STS] = HES_SPMI_PON_RT_KPDPWR;
	f.chnl_regs[2][HES_PMIC_REG_PERPH_TYPE] = 0x01U;
	f.chnl_regs[2][HES_PMIC_REG_PERPH_SUBTYPE] = 0x04U;

	f.map[4] = HES_SPMI_FLASH_PPID;
	f.owner0[4] = 3U; /* non-EE0 only */
	f.obs_regs[4][HES_PMIC_REG_PERPH_TYPE] = 0x18U;
	f.obs_regs[4][HES_PMIC_REG_PERPH_SUBTYPE] = 0x07U;

	/* Bus 1 APIDs 10..15 (local 0..5) */
	f.map[12] = HES_SPMI_FAN_PWR_GPIO_PPID;
	f.owner1[2] = 0U; /* local index = 12 - 10 = 2 */
	f.obs_regs[12][HES_PMIC_REG_PERPH_TYPE] = HES_PMIC_TYPE_GPIO;
	f.obs_regs[12][HES_PMIC_REG_PERPH_SUBTYPE] = 0x10U;
	f.chnl_regs[12][HES_PMIC_REG_PERPH_TYPE] = HES_PMIC_TYPE_GPIO;
	f.chnl_regs[12][HES_PMIC_REG_PERPH_SUBTYPE] = 0x10U;
	return f;
}

static void test_probe(void)
{
	struct fake_arb f = make_v8_arb();
	const struct hes_spmi_mmio io = { &f, fake_rd, fake_wr };
	struct hes_spmi_info info;

	assert(hes_spmi_probe(NULL, &info) == HES_SPMI_EINVAL);
	assert(hes_spmi_probe(&io, NULL) == HES_SPMI_EINVAL);
	assert(hes_spmi_probe(&io, &info) == HES_SPMI_OK);
	assert(info.is_v8 && info.bus0_count == 10U && info.bus1_count == 6U);
	assert(info.obs_stride == 0x20U && info.rw_stride == 0x200U && info.ppid_mask == 0x1FFFU);

	/* v7 probe */
	f.core[0] = 0x70000000U;
	f.core[1] = 128U;
	f.core[2] = 999U; /* ignored on v7 */
	assert(hes_spmi_probe(&io, &info) == HES_SPMI_OK);
	assert(!info.is_v8 && info.bus0_count == 128U && info.bus1_count == 0U);

	/* Invalid versions and counts */
	f.core[0] = 0x6FFFFFFFU;
	assert(hes_spmi_probe(&io, &info) == HES_SPMI_EIO);
	f.core[0] = 0xFFFFFFFFU;
	assert(hes_spmi_probe(&io, &info) == HES_SPMI_EIO);
	f.core[0] = 0x80000000U;
	f.core[1] = 0U;
	assert(hes_spmi_probe(&io, &info) == HES_SPMI_ERANGE);
	f.core[1] = 8192U;
	f.core[2] = 1U;
	assert(hes_spmi_probe(&io, &info) == HES_SPMI_ERANGE);
}

static void test_find_and_rw(void)
{
	struct fake_arb f = make_v8_arb();
	const struct hes_spmi_mmio io = { &f, fake_rd, fake_wr };
	struct hes_spmi_info info;
	struct hes_spmi_channel ch;

	assert(hes_spmi_probe(&io, &info) == HES_SPMI_OK);

	/* Bus 0 prefers EE0 duplicate */
	assert(hes_spmi_find_channel(&io, &info, 0U, HES_SPMI_PON_PPID, false, &ch) == HES_SPMI_OK);
	assert(ch.apid == 2U && ch.local_apid == 2U && ch.owner == 0U);
	assert(hes_spmi_find_channel(&io, &info, 0U, HES_SPMI_PON_PPID, true, &ch) == HES_SPMI_OK);

	/* Honor .117: last AP-owned duplicate wins, even without IRQ bit31.
	 * A later foreign duplicate must never override the AP write owner. */
	f.map[7] = HES_SPMI_PON_PPID;
	f.owner0[7] = 0U;
	f.map[8] = 0x80000000U | HES_SPMI_PON_PPID;
	f.owner0[8] = 2U;
	assert(hes_spmi_find_channel(&io, &info, 0U, HES_SPMI_PON_PPID, true, &ch) == HES_SPMI_OK);
	assert(ch.apid == 7U && ch.local_apid == 7U && ch.owner == 0U);
	assert(hes_spmi_find_channel(&io, &info, 0U, HES_SPMI_PON_PPID, false, &ch) == HES_SPMI_OK);
	assert(ch.apid == 7U);
	f.map[7] = f.map[8] = 0U;

	/* Non-EE0 channel allowed for read, refused for EE0 write */
	assert(hes_spmi_find_channel(&io, &info, 0U, HES_SPMI_FLASH_PPID, false, &ch) == HES_SPMI_OK);
	assert(ch.apid == 4U && ch.owner == 3U);
	assert(hes_spmi_find_channel(&io, &info, 0U, HES_SPMI_FLASH_PPID, true, &ch) == HES_SPMI_EACCES);

	/* Bus 1 uses local owner index (apid - bus0_count) */
	assert(hes_spmi_find_channel(&io, &info, 1U, HES_SPMI_FAN_PWR_GPIO_PPID, true, &ch) == HES_SPMI_OK);
	assert(ch.apid == 12U && ch.local_apid == 2U && ch.owner == 0U);

	/* Missing / bad bus / bad PPID */
	assert(hes_spmi_find_channel(&io, &info, 0U, 0x123U, false, &ch) == HES_SPMI_ENOENT);
	assert(hes_spmi_find_channel(&io, &info, 0U, 0x123U, true, &ch) == HES_SPMI_EACCES);
	assert(hes_spmi_find_channel(&io, &info, 2U, 0x013U, false, &ch) == HES_SPMI_EINVAL);
	assert(hes_spmi_find_channel(&io, &info, 0U, 0x2000U, false, &ch) == HES_SPMI_EINVAL);

	/* Bus 1 rejected on v7 */
	struct hes_spmi_info v7 = info;
	v7.is_v8 = false;
	v7.bus1_count = 0U;
	assert(hes_spmi_find_channel(&io, &v7, 1U, HES_SPMI_FAN_PWR_GPIO_PPID, false, &ch) == HES_SPMI_ENOENT);

	/* Observer read, channel read/write, error, timeout, bounds */
	uint8_t val = 0U;
	assert(hes_spmi_obs_read8(&io, &info, 2U, HES_PMIC_REG_INT_RT_STS, &val) == HES_SPMI_OK);
	assert(val == HES_SPMI_PON_RT_KPDPWR);
	assert(hes_spmi_chnl_write8(&io, &info, 12U, HES_PMIC_GPIO_EN_CTL, 0x80U) == HES_SPMI_OK);
	assert(hes_spmi_chnl_read8(&io, &info, 12U, HES_PMIC_GPIO_EN_CTL, &val) == HES_SPMI_OK && val == 0x80U);
	assert(hes_spmi_obs_read8(&io, &info, 12U, HES_PMIC_GPIO_EN_CTL, &val) == HES_SPMI_OK && val == 0x80U);

	/* Out-of-bounds APID */
	assert(hes_spmi_obs_read8(&io, &info, 0x400000U / 0x20U, 0x04U, &val) == HES_SPMI_ERANGE);
	assert(hes_spmi_chnl_write8(&io, &info, 0x400000U / 0x200U, 0x46U, 0x00U) == HES_SPMI_ERANGE);

	/* Bus error and timeout */
	f.obs_err = true;
	assert(hes_spmi_obs_read8(&io, &info, 2U, 0x10U, &val) == HES_SPMI_EIO);
	f.obs_err = false;
	f.chnl_err = true;
	assert(hes_spmi_chnl_write8(&io, &info, 12U, 0x46U, 0x00U) == HES_SPMI_EIO);
	f.chnl_err = false;
	f.force_timeout = true;
	assert(hes_spmi_obs_read8(&io, &info, 2U, 0x10U, &val) == HES_SPMI_ETIMEDOUT);
	assert(hes_spmi_chnl_write8(&io, &info, 12U, 0x46U, 0x00U) == HES_SPMI_ETIMEDOUT);
	f.force_timeout = false;

	/* Identity cross-check */
	uint8_t type = 0U, sub = 0U;
	assert(hes_spmi_verify_channel_identity(&io, &info, 12U, &type, &sub) == HES_SPMI_OK);
	assert(type == HES_PMIC_TYPE_GPIO && sub == 0x10U);
	f.chnl_regs[12][HES_PMIC_REG_PERPH_SUBTYPE] = 0x11U;
	assert(hes_spmi_verify_channel_identity(&io, &info, 12U, &type, &sub) == HES_SPMI_EIO);
	f.chnl_regs[12][HES_PMIC_REG_PERPH_SUBTYPE] = 0x10U;
	f.obs_regs[12][HES_PMIC_REG_PERPH_TYPE] = 0x00U;
	f.chnl_regs[12][HES_PMIC_REG_PERPH_TYPE] = 0x00U;
	assert(hes_spmi_verify_channel_identity(&io, &info, 12U, &type, &sub) == HES_SPMI_EIO);
}

static void test_contiguous_write16(void)
{
	static struct fake_arb f;
	f = make_v8_arb();
	const struct hes_spmi_mmio io = { &f, fake_rd, fake_wr };
	struct hes_spmi_info info;
	assert(hes_spmi_probe(&io, &info) == HES_SPMI_OK);

	/* Every two-byte value must travel as one CMD after one packed WDATA.
	 * Sentinels catch an extra byte, reversed order, and stale high bytes. */
	f.chnl_regs[12][0x43] = 0x39U;
	f.chnl_regs[12][0x46] = 0xA7U;
	for (uint32_t value = 0U; value <= UINT16_MAX; ++value) {
		const uint32_t cmds = f.chnl_writes, data = f.wdata_writes, polls = f.poll_calls;
		assert(hes_spmi_chnl_write16le(&io, &info, 12U, 0x44U, (uint16_t)value) == HES_SPMI_OK);
		assert(f.chnl_writes == cmds + 1U && f.wdata_writes == data + 1U);
		assert(f.poll_calls == polls + 1U && f.last_chnl_cmd == 0x441U);
		assert(f.chnl_wdata[12] == value);
		assert(f.chnl_regs[12][0x44] == (value & 0xFFU));
		assert(f.chnl_regs[12][0x45] == (value >> 8));
		assert(f.chnl_regs[12][0x43] == 0x39U && f.chnl_regs[12][0x46] == 0xA7U);
	}
	uint8_t byte = 0U;
	assert(hes_spmi_obs_read8(&io, &info, 12U, 0x44U, &byte) == HES_SPMI_OK && byte == 0xFFU);
	assert(hes_spmi_obs_read8(&io, &info, 12U, 0x45U, &byte) == HES_SPMI_OK && byte == 0xFFU);

	/* Peripheral endpoints, and an 8-bit write following a wide one. */
	assert(hes_spmi_chnl_write16le(&io, &info, 12U, 0U, 0xA501U) == HES_SPMI_OK);
	assert(f.chnl_regs[12][0] == 1U && f.chnl_regs[12][1] == 0xA5U);
	assert(hes_spmi_chnl_write16le(&io, &info, 12U, 0xFEU, 0x3AC7U) == HES_SPMI_OK);
	assert(f.chnl_regs[12][0xFE] == 0xC7U && f.chnl_regs[12][0xFF] == 0x3AU);
	assert(hes_spmi_chnl_write8(&io, &info, 12U, 0xFEU, 0x19U) == HES_SPMI_OK);
	assert(f.last_chnl_cmd == 0xFE0U && f.chnl_wdata[12] == 0x19U);
	assert(f.chnl_regs[12][0xFE] == 0x19U && f.chnl_regs[12][0xFF] == 0x3AU);
	assert(hes_spmi_chnl_write8(&io, &info, 12U, 0xFFU, 0x28U) == HES_SPMI_OK);
	assert(f.chnl_regs[12][0xFF] == 0x28U);

	/* Reject malformed requests without data, commands, or even status reads. */
	const uint32_t cmds = f.chnl_writes, data = f.wdata_writes, polls = f.poll_calls;
	assert(hes_spmi_chnl_write16le(NULL, &info, 12U, 0x44U, 1U) == HES_SPMI_EINVAL);
	assert(hes_spmi_chnl_write16le(&io, NULL, 12U, 0x44U, 1U) == HES_SPMI_EINVAL);
	struct hes_spmi_mmio bad = io;
	bad.read32 = NULL;
	assert(hes_spmi_chnl_write16le(&bad, &info, 12U, 0x44U, 1U) == HES_SPMI_EINVAL);
	bad = io;
	bad.write32 = NULL;
	assert(hes_spmi_chnl_write16le(&bad, &info, 12U, 0x44U, 1U) == HES_SPMI_EINVAL);
	assert(hes_spmi_chnl_write16le(&io, &info, 12U, 0xFFU, 1U) == HES_SPMI_ERANGE);
	assert(hes_spmi_chnl_write16le(&io, &info, HES_SPMI_CHNLS_SIZE / info.rw_stride,
	                              0x44U, 1U) == HES_SPMI_ERANGE);
	assert(hes_spmi_chnl_write16le(&io, &info, UINT32_MAX, 0x44U, 1U) == HES_SPMI_ERANGE);
	struct hes_spmi_info malformed = info;
	malformed.rw_stride = 0x10U;
	assert(hes_spmi_chnl_write16le(&io, &malformed, 0U, 0x44U, 1U) == HES_SPMI_ERANGE);
	assert(f.chnl_writes == cmds && f.wdata_writes == data && f.poll_calls == polls);

	/* Report a failed or indeterminate transfer; never split or retry it.
	 * This model deliberately allows the write to take effect before error. */
	f.chnl_err = true;
	assert(hes_spmi_chnl_write16le(&io, &info, 12U, 0x44U, 0x0180U) == HES_SPMI_EIO);
	assert(f.chnl_writes == cmds + 1U && f.wdata_writes == data + 1U);
	assert(f.chnl_regs[12][0x44] == 0x80U && f.chnl_regs[12][0x45] == 1U);
	f.chnl_err = false;
	f.force_timeout = true;
	const uint32_t before_timeout = f.poll_calls;
	assert(hes_spmi_chnl_write16le(&io, &info, 12U, 0x44U, 0x003FU) == HES_SPMI_ETIMEDOUT);
	assert(f.poll_calls - before_timeout == HES_SPMI_POLL_LIMIT);
	assert(f.chnl_writes == cmds + 2U && f.wdata_writes == data + 2U);
	assert(f.chnl_regs[12][0x44] == 0x3FU && f.chnl_regs[12][0x45] == 0U);
}

static void test_gpio_and_pwm(void)
{
	assert(hes_pmic_gpio_is_valid(HES_PMIC_TYPE_GPIO, 0x10U));
	assert(!hes_pmic_gpio_is_valid(0x01U, 0x10U));
	assert(!hes_pmic_gpio_is_valid(HES_PMIC_TYPE_GPIO, 0x00U));
	assert(!hes_pmic_gpio_is_valid(HES_PMIC_TYPE_GPIO, 0xFFU));
	assert(hes_pmic_gpio_input_high(0x01U) && !hes_pmic_gpio_input_high(0x00U));

	struct hes_spmi_reg_write seq[8];
	assert(hes_pmic_gpio_build_output(1U, 2U, true, seq, 5U) == 0U);
	assert(hes_pmic_gpio_build_output(1U, 2U, true, seq, 6U) == 6U);
	assert(seq[4].reg == HES_PMIC_GPIO_DIG_OUT_SRC && seq[4].value == 0x80U);
	assert(seq[5].reg == HES_PMIC_GPIO_EN_CTL && seq[5].value == 0x80U);
	assert(hes_pmic_gpio_build_output(1U, 2U, false, seq, 6U) == 6U);
	assert(seq[4].value == 0x00U);

	assert(hes_pmic_gpio_build_alt_func(1U, 2U, 0U, seq, 6U) == 0U);
	assert(hes_pmic_gpio_build_alt_func(1U, 2U, 7U, seq, 6U) == 0U);
	assert(hes_pmic_gpio_build_alt_func(1U, 2U, 2U, seq, 6U) == 6U);
	assert(seq[4].reg == HES_PMIC_GPIO_DIG_OUT_SRC && seq[4].value == 2U);

	assert(hes_pmic_pwm_is_valid(0x0BU, 0x0BU));
	assert(hes_pmic_pwm_is_valid(0x0BU, 0x0CU));
	assert(hes_pmic_pwm_is_valid(0x02U, 0x11U));
	assert(!hes_pmic_pwm_is_valid(0x10U, 0x0BU));
	assert(!hes_pmic_pwm_is_valid(0x0BU, 0x01U));

	assert(hes_pmic_pwm_build_25khz(0x0BU, 0x0CU, 101U, seq, 7U) == 0U);
	assert(hes_pmic_pwm_build_25khz(0x0BU, 0x0CU, 0U, seq, 3U) == 0U);
	assert(hes_pmic_pwm_build_25khz(0x0BU, 0x0CU, 0U, seq, 4U) == 4U);
	assert(seq[0].reg == HES_PMIC_PWM_ENABLE_CTL && seq[0].value == 0x00U);
	assert(seq[3].reg == HES_PMIC_PWM_SYNC && seq[3].value == 0x01U);

	assert(hes_pmic_pwm_build_25khz(0x0BU, 0x0CU, 50U, seq, 6U) == 0U);
	assert(hes_pmic_pwm_build_25khz(0x0BU, 0x0CU, 50U, seq, 7U) == 7U);
	assert(seq[0].value == 0x03U && seq[1].value == (1U << 5));
	assert(seq[3].value == 128U && seq[4].value == 0U);
	assert(seq[5].value == HES_PMIC_PWM_EN_BITS && seq[6].value == 0x01U);

	assert(hes_pmic_pwm_build_25khz(0x0BU, 0x0BU, 100U, seq, 7U) == 7U);
	assert(seq[0].value == 0x13U && seq[1].value == 0x00U);
	assert(seq[3].value == 0xFFU && seq[4].value == 0x01U);

	assert(HES_SPMI_PPID(1U, 0xEE00U) == HES_SPMI_FLASH_PPID);
	assert(HES_SPMI_PPID(0U, 0x1300U) == HES_SPMI_PON_PPID);
	assert(HES_SPMI_PPID(1U, 0xEB00U) == HES_SPMI_FAN_PWM_PPID);
	assert(HES_SPMI_PPID(1U, 0x9000U) == HES_SPMI_FAN_PWM_GPIO_PPID);
	assert(HES_SPMI_PPID(3U, 0x9100U) == HES_SPMI_FAN_FG_GPIO_PPID);
	assert(HES_SPMI_PPID(7U, 0x9200U) == HES_SPMI_FAN_PWR_GPIO_PPID);
}

static void test_fan_pwm_readback(void)
{
	struct hes_fan_pwm_clock c;
	/* #33/#34: a valid zero selector is not a 19.2 MHz measurement. */
	assert(hes_fan_pwm_decode_clock(0x13U, 0x0BU, 0x04U, 0U, &c));
	assert(c.bits == 9U && c.selector == 0U && c.source_hz == 0U);
	assert(c.prediv == 1U && c.exponent == 0U);

	/* Synthetic host vectors only. */
	assert(hes_fan_pwm_decode_clock(0x13U, 0x0BU, 0x03U, 0x22U, &c));
	assert(c.selector == 3U && c.source_hz == 19200000U && c.bits == 6U);
	assert(c.prediv == 3U && c.exponent == 2U);
	assert(c.source_hz == 25000U * c.prediv * (1U << (c.bits + c.exponent)));
	assert(hes_fan_pwm_decode_clock(0x13U, 0x0BU, 0x05U, 0x47U, &c));
	assert(c.source_hz == 1024U && c.prediv == 5U && c.exponent == 7U);
	assert(hes_fan_pwm_decode_clock(0x13U, 0x0BU, 0x06U, 0x60U, &c));
	assert(c.source_hz == 32768U && c.prediv == 6U && c.bits == 9U);
	assert(!hes_fan_pwm_decode_clock(0x13U, 0x0BU, 0x13U, 0U, &c));
	assert(!c.source_hz && !c.bits && !c.prediv);
	assert(!hes_fan_pwm_decode_clock(0x13U, 0x0BU, 4U, 0x08U, &c));
	assert(!hes_fan_pwm_decode_clock(0x10U, 0x0BU, 4U, 0U, &c));
	assert(!hes_fan_pwm_decode_clock(0x13U, 0x0CU, 4U, 0U, &c));
	assert(!hes_fan_pwm_decode_clock(0x13U, 0x0BU, 4U, 0U, NULL));

	struct hes_spmi_reg_write seq[7];
	assert(!hes_pmic_pwm_is_valid(0x13U, 0x0BU));
	for (unsigned pct = 0; pct <= 100U; ++pct)
		assert(hes_pmic_pwm_build_25khz(0x13U, 0x0BU, pct, seq, 7U) == 0U);
}

static void test_cached_channel_recheck(void)
{
	struct fake_arb f = make_v8_arb();
	const struct hes_spmi_mmio io = { &f, fake_rd, fake_wr };
	struct hes_spmi_info info;
	struct hes_spmi_channel ch;
	assert(!hes_spmi_probe(&io, &info));
	assert(!hes_spmi_check_channel(&io, &info, 0U, HES_SPMI_PON_PPID, 2U, true, &ch));
	assert(ch.apid == 2U && ch.local_apid == 2U && ch.owner == 0U);
	f.owner0[2] = 1U;
	assert(hes_spmi_check_channel(&io, &info, 0U, HES_SPMI_PON_PPID, 2U, true, &ch) == HES_SPMI_EACCES);
	assert(!hes_spmi_check_channel(&io, &info, 0U, HES_SPMI_PON_PPID, 2U, false, &ch));
	assert(ch.owner == 1U);
	f.owner0[2] = 0U;
	f.map[2] = HES_SPMI_FLASH_PPID;
	assert(hes_spmi_check_channel(&io, &info, 0U, HES_SPMI_PON_PPID, 2U, true, &ch) == HES_SPMI_ENOENT);
	f.map[2] = 0U;
	assert(hes_spmi_check_channel(&io, &info, 0U, 0U, 2U, true, &ch) == HES_SPMI_ENOENT);
	assert(!hes_spmi_check_channel(&io, &info, 1U, HES_SPMI_FAN_PWR_GPIO_PPID, 12U, true, &ch));
	assert(ch.local_apid == 2U && ch.apid == 12U && ch.owner == 0U);
	f.owner1[2] = 5U;
	assert(hes_spmi_check_channel(&io, &info, 1U, HES_SPMI_FAN_PWR_GPIO_PPID, 12U, true, &ch) == HES_SPMI_EACCES);
	assert(hes_spmi_check_channel(&io, &info, 0U, 1U, 10U, false, &ch) == HES_SPMI_ERANGE);
	assert(hes_spmi_check_channel(&io, &info, 1U, 1U, 9U, false, &ch) == HES_SPMI_ERANGE);
	assert(hes_spmi_check_channel(&io, &info, 1U, 1U, 16U, false, &ch) == HES_SPMI_ERANGE);
	assert(hes_spmi_check_channel(NULL, &info, 0U, 1U, 2U, false, &ch) == HES_SPMI_EINVAL);
	assert(hes_spmi_check_channel(&io, NULL, 0U, 1U, 2U, false, &ch) == HES_SPMI_EINVAL);
	assert(hes_spmi_check_channel(&io, &info, 2U, 1U, 2U, false, &ch) == HES_SPMI_EINVAL);
	assert(hes_spmi_check_channel(&io, &info, 0U, 0x2000U, 2U, false, &ch) == HES_SPMI_EINVAL);
	assert(hes_spmi_check_channel(&io, &info, 0U, 1U, 2U, false, NULL) == HES_SPMI_EINVAL);
	info.is_v8 = false;
	assert(hes_spmi_check_channel(&io, &info, 1U, 1U, 12U, false, &ch) == HES_SPMI_ENOENT);
	info.is_v8 = true; info.bus1_count = HES_SPMI_MAX_APIDS;
	assert(hes_spmi_check_channel(&io, &info, 1U, 1U, 12U, false, &ch) == HES_SPMI_ERANGE);
	assert(!f.obs_writes && !f.chnl_writes && !f.wdata_writes);
}

int main(void)
{
	test_probe();
	test_find_and_rw();
	test_contiguous_write16();
	test_gpio_and_pwm();
	test_fan_pwm_readback();
	test_cached_channel_recheck();
	puts("test_hes_spmi_proto: all tests passed");
	return 0;
}
