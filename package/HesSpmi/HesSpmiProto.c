/* SPDX-License-Identifier: BSD-2-Clause-Patent */
/*
 * Clean-room freestanding protocol implementation for Qualcomm SPMI PMIC
 * Arbiter v7/v8, PMIC GPIO LV/MV, and PMIC LPG/PWM register sequences.
 */
#include "HesSpmiProto.h"

static bool io_valid(const struct hes_spmi_mmio *io)
{
	return io != NULL && io->read32 != NULL && io->write32 != NULL;
}

static int poll_status(const struct hes_spmi_mmio *io, enum hes_spmi_region rgn, uint32_t ch_off)
{
	for (uint32_t i = 0; i < HES_SPMI_POLL_LIMIT; ++i) {
		const uint32_t st = io->read32(io->ctx, rgn, ch_off + HES_SPMI_REG_STATUS);
		if ((st & HES_SPMI_STATUS_DONE) != 0U)
			return (st & HES_SPMI_STATUS_ERR_MASK) != 0U ? HES_SPMI_EIO : HES_SPMI_OK;
	}
	return HES_SPMI_ETIMEDOUT;
}

int hes_spmi_probe(const struct hes_spmi_mmio *io, struct hes_spmi_info *out)
{
	if (!io || !io->read32 || !out)
		return HES_SPMI_EINVAL;

	const uint32_t ver = io->read32(io->ctx, HES_SPMI_RGN_CORE, HES_SPMI_CORE_VERSION);
	if (ver == 0xFFFFFFFFU || ver < HES_SPMI_VER_V7_MIN)
		return HES_SPMI_EIO;

	const bool is_v8 = ver >= HES_SPMI_VER_V8_MIN;
	const uint32_t bus0 = io->read32(io->ctx, HES_SPMI_RGN_CORE, HES_SPMI_CORE_BUS0_CNT) &
	                      HES_SPMI_CORE_CNT_MASK;
	const uint32_t bus1 = is_v8
	    ? (io->read32(io->ctx, HES_SPMI_RGN_CORE, HES_SPMI_CORE_BUS1_CNT) & HES_SPMI_CORE_CNT_MASK)
	    : 0U;

	if (bus0 == 0U || bus0 > HES_SPMI_MAX_APIDS || bus1 > HES_SPMI_MAX_APIDS - bus0)
		return HES_SPMI_ERANGE;

	out->version    = ver;
	out->bus0_count = bus0;
	out->bus1_count = bus1;
	out->obs_stride = HES_SPMI_OBS_STRIDE_V8;
	out->rw_stride  = HES_SPMI_RW_STRIDE_V8;
	out->ppid_mask  = HES_SPMI_PPID_MASK_V8;
	out->is_v8      = is_v8;
	return HES_SPMI_OK;
}

int hes_spmi_find_channel(const struct hes_spmi_mmio *io,
                          const struct hes_spmi_info *info,
                          uint32_t bus, uint32_t ppid, bool require_ee0,
                          struct hes_spmi_channel *out)
{
	if (!io || !io->read32 || !info || !out)
		return HES_SPMI_EINVAL;
	if (bus > 1U || ppid > info->ppid_mask || info->ppid_mask == 0U)
		return HES_SPMI_EINVAL;
	if (bus == 1U && (!info->is_v8 || info->bus1_count == 0U))
		return HES_SPMI_ENOENT;

	const uint32_t start = (bus == 1U) ? info->bus0_count : 0U;
	const uint32_t count = (bus == 1U) ? info->bus1_count : info->bus0_count;
	if (count == 0U || start > HES_SPMI_MAX_APIDS || count > HES_SPMI_MAX_APIDS - start)
		return HES_SPMI_ERANGE;
	if ((uint64_t)(start + count) * 4ULL > HES_SPMI_CHNL_MAP_SIZE ||
	    (uint64_t)count * 4ULL > HES_SPMI_OWNER_SIZE)
		return HES_SPMI_ERANGE;

	const enum hes_spmi_region owner_rgn = (bus == 1U) ? HES_SPMI_RGN_OWNER1 : HES_SPMI_RGN_OWNER0;
	bool found = false;
	struct hes_spmi_channel best = { 0U, 0U, 0U };

	for (uint32_t apid = start; apid < start + count; ++apid) {
		const uint32_t map = io->read32(io->ctx, HES_SPMI_RGN_MAP, apid * 4U);
		if (map == 0U || (map & info->ppid_mask) != ppid)
			continue;

		const uint32_t local = apid - start;
		const uint32_t owner = io->read32(io->ctx, owner_rgn, local * 4U) & 7U;
		if (!found || owner == HES_SPMI_OWNER_EE0) {
			best.apid       = apid;
			best.local_apid = local;
			best.owner      = owner;
			found           = true;
		}
		/* HES .117 pmic_arb_init_apid_v8 and the pinned Honor reference
		 * use the last AP write owner for duplicate PPIDs. IRQ routing
		 * does not grant write ownership. Keep scanning after an EE0 hit. */
	}

	if (!found)
		return require_ee0 ? HES_SPMI_EACCES : HES_SPMI_ENOENT;
	if (require_ee0 && best.owner != HES_SPMI_OWNER_EE0)
		return HES_SPMI_EACCES;

	*out = best;
	return HES_SPMI_OK;
}

int hes_spmi_check_channel(const struct hes_spmi_mmio *io,
                           const struct hes_spmi_info *info,
                           uint32_t bus, uint32_t ppid, uint32_t apid,
                           bool require_ee0, struct hes_spmi_channel *out)
{
	if (!io || !io->read32 || !info || !out || bus > 1U ||
	    info->ppid_mask == 0U || ppid > info->ppid_mask) return HES_SPMI_EINVAL;
	if (bus == 1U && (!info->is_v8 || info->bus1_count == 0U)) return HES_SPMI_ENOENT;
	const uint32_t start = bus == 1U ? info->bus0_count : 0U;
	const uint32_t count = bus == 1U ? info->bus1_count : info->bus0_count;
	if (count == 0U || start > HES_SPMI_MAX_APIDS || count > HES_SPMI_MAX_APIDS - start ||
	    (uint64_t)(start + count) * 4U > HES_SPMI_CHNL_MAP_SIZE ||
	    (uint64_t)count * 4U > HES_SPMI_OWNER_SIZE ||
	    apid < start || apid - start >= count) return HES_SPMI_ERANGE;
	const uint32_t map = io->read32(io->ctx, HES_SPMI_RGN_MAP, apid * 4U);
	if (map == 0U || (map & info->ppid_mask) != ppid) return HES_SPMI_ENOENT;
	const enum hes_spmi_region rgn = bus == 1U ? HES_SPMI_RGN_OWNER1 : HES_SPMI_RGN_OWNER0;
	const uint32_t owner = io->read32(io->ctx, rgn, (apid - start) * 4U) & 7U;
	if (require_ee0 && owner != HES_SPMI_OWNER_EE0) return HES_SPMI_EACCES;
	*out = (struct hes_spmi_channel){ apid, apid - start, owner };
	return HES_SPMI_OK;
}

static bool ch_offset(uint32_t apid, uint32_t stride, uint64_t rgn_size, uint32_t *off_out)
{
	if (stride < 0x20U)
		return false;
	const uint64_t off = (uint64_t)apid * (uint64_t)stride;
	if (off > rgn_size || rgn_size - off < 0x20ULL || off > UINT32_MAX - 0x20U)
		return false;
	*off_out = (uint32_t)off;
	return true;
}

int hes_spmi_obs_read8(const struct hes_spmi_mmio *io,
                       const struct hes_spmi_info *info,
                       uint32_t apid, uint8_t reg, uint8_t *val_out)
{
	if (!io_valid(io) || !info || !val_out)
		return HES_SPMI_EINVAL;

	uint32_t off = 0U;
	if (!ch_offset(apid, info->obs_stride, HES_SPMI_OBSRVR_SIZE, &off))
		return HES_SPMI_ERANGE;

	io->write32(io->ctx, HES_SPMI_RGN_OBSRVR, off + HES_SPMI_REG_CMD,
	            (HES_SPMI_OPC_EXT_READL << 27) | ((uint32_t)reg << 4));
	const int rc = poll_status(io, HES_SPMI_RGN_OBSRVR, off);
	if (rc != HES_SPMI_OK)
		return rc;

	*val_out = (uint8_t)(io->read32(io->ctx, HES_SPMI_RGN_OBSRVR, off + HES_SPMI_REG_RDATA0) & 0xFFU);
	return HES_SPMI_OK;
}

int hes_spmi_chnl_read8(const struct hes_spmi_mmio *io,
                        const struct hes_spmi_info *info,
                        uint32_t apid, uint8_t reg, uint8_t *val_out)
{
	if (!io_valid(io) || !info || !val_out)
		return HES_SPMI_EINVAL;

	uint32_t off = 0U;
	if (!ch_offset(apid, info->rw_stride, HES_SPMI_CHNLS_SIZE, &off))
		return HES_SPMI_ERANGE;

	io->write32(io->ctx, HES_SPMI_RGN_CHNLS, off + HES_SPMI_REG_CMD,
	            (HES_SPMI_OPC_EXT_READL << 27) | ((uint32_t)reg << 4));
	const int rc = poll_status(io, HES_SPMI_RGN_CHNLS, off);
	if (rc != HES_SPMI_OK)
		return rc;

	*val_out = (uint8_t)(io->read32(io->ctx, HES_SPMI_RGN_CHNLS, off + HES_SPMI_REG_RDATA0) & 0xFFU);
	return HES_SPMI_OK;
}

static int chnl_write(const struct hes_spmi_mmio *io,
                       const struct hes_spmi_info *info,
                       uint32_t apid, uint8_t reg, uint16_t val, uint8_t count)
{
	if (!io_valid(io) || !info)
		return HES_SPMI_EINVAL;
	if (count == 2U && reg == 0xFFU)
		return HES_SPMI_ERANGE;

	uint32_t off = 0U;
	if (!ch_offset(apid, info->rw_stride, HES_SPMI_CHNLS_SIZE, &off))
		return HES_SPMI_ERANGE;

	io->write32(io->ctx, HES_SPMI_RGN_CHNLS, off + HES_SPMI_REG_WDATA0, (uint32_t)val);
	/* The low command bits encode byte count minus one. WDATA0 packs the
	 * low-address byte in bits 7:0, independent of the host byte order. */
	io->write32(io->ctx, HES_SPMI_RGN_CHNLS, off + HES_SPMI_REG_CMD,
	            (HES_SPMI_OPC_EXT_WRITEL << 27) | ((uint32_t)reg << 4) | (count - 1U));
	return poll_status(io, HES_SPMI_RGN_CHNLS, off);
}

int hes_spmi_chnl_write8(const struct hes_spmi_mmio *io,
                         const struct hes_spmi_info *info,
                         uint32_t apid, uint8_t reg, uint8_t val)
{
	return chnl_write(io, info, apid, reg, val, 1U);
}

int hes_spmi_chnl_write16le(const struct hes_spmi_mmio *io,
                            const struct hes_spmi_info *info,
                            uint32_t apid, uint8_t reg, uint16_t val)
{
	return chnl_write(io, info, apid, reg, val, 2U);
}

int hes_spmi_verify_channel_identity(const struct hes_spmi_mmio *io,
                                     const struct hes_spmi_info *info,
                                     uint32_t apid,
                                     uint8_t *type_out, uint8_t *subtype_out)
{
	uint8_t o_type = 0U, o_sub = 0U, c_type = 0U, c_sub = 0U;
	int rc = hes_spmi_obs_read8(io, info, apid, HES_PMIC_REG_PERPH_TYPE, &o_type);
	if (rc == HES_SPMI_OK)
		rc = hes_spmi_obs_read8(io, info, apid, HES_PMIC_REG_PERPH_SUBTYPE, &o_sub);
	if (rc == HES_SPMI_OK)
		rc = hes_spmi_chnl_read8(io, info, apid, HES_PMIC_REG_PERPH_TYPE, &c_type);
	if (rc == HES_SPMI_OK)
		rc = hes_spmi_chnl_read8(io, info, apid, HES_PMIC_REG_PERPH_SUBTYPE, &c_sub);
	if (rc != HES_SPMI_OK)
		return rc;
	if (o_type == 0x00U || o_type == 0xFFU || o_type != c_type || o_sub != c_sub)
		return HES_SPMI_EIO;

	if (type_out)
		*type_out = o_type;
	if (subtype_out)
		*subtype_out = o_sub;
	return HES_SPMI_OK;
}

bool hes_pmic_gpio_is_valid(uint8_t type, uint8_t subtype)
{
	return type == HES_PMIC_TYPE_GPIO && subtype != 0x00U && subtype != 0xFFU;
}

bool hes_pmic_gpio_input_high(uint8_t status1)
{
	return (status1 & 0x01U) != 0U;
}

size_t hes_pmic_gpio_build_output(uint8_t vin, uint8_t drv, bool high,
                                  struct hes_spmi_reg_write *out, size_t cap)
{
	if (!out || cap < 6U)
		return 0U;

	out[0] = (struct hes_spmi_reg_write){ HES_PMIC_GPIO_DIG_PULL_CTL, HES_PMIC_GPIO_PULL_NONE };
	out[1] = (struct hes_spmi_reg_write){ HES_PMIC_GPIO_DIG_VIN_CTL,  vin };
	out[2] = (struct hes_spmi_reg_write){ HES_PMIC_GPIO_DIG_OUT_DRV,  drv };
	out[3] = (struct hes_spmi_reg_write){ HES_PMIC_GPIO_MODE_CTL,     HES_PMIC_GPIO_MODE_OUT };
	out[4] = (struct hes_spmi_reg_write){ HES_PMIC_GPIO_DIG_OUT_SRC,  high ? HES_PMIC_GPIO_OUT_HIGH : 0x00U };
	out[5] = (struct hes_spmi_reg_write){ HES_PMIC_GPIO_EN_CTL,       HES_PMIC_GPIO_EN_MASTER };
	return 6U;
}

size_t hes_pmic_gpio_build_alt_func(uint8_t vin, uint8_t drv, uint8_t alt_src,
                                    struct hes_spmi_reg_write *out, size_t cap)
{
	if (!out || cap < 6U || alt_src < 1U || alt_src > 6U)
		return 0U;

	out[0] = (struct hes_spmi_reg_write){ HES_PMIC_GPIO_DIG_PULL_CTL, HES_PMIC_GPIO_PULL_NONE };
	out[1] = (struct hes_spmi_reg_write){ HES_PMIC_GPIO_DIG_VIN_CTL,  vin };
	out[2] = (struct hes_spmi_reg_write){ HES_PMIC_GPIO_DIG_OUT_DRV,  drv };
	out[3] = (struct hes_spmi_reg_write){ HES_PMIC_GPIO_MODE_CTL,     HES_PMIC_GPIO_MODE_OUT };
	out[4] = (struct hes_spmi_reg_write){ HES_PMIC_GPIO_DIG_OUT_SRC,  alt_src };
	out[5] = (struct hes_spmi_reg_write){ HES_PMIC_GPIO_EN_CTL,       HES_PMIC_GPIO_EN_MASTER };
	return 6U;
}

/* PMH0101, PM8350C-compatible standard PWM. Restrict this interpretation to
 * the type/subtype observed on the HES-W00 fan channel. Do not infer output
 * frequency from a disabled channel or treat a clock selector as a measurement. */
bool hes_fan_pwm_decode_clock(uint8_t type, uint8_t subtype, uint8_t size_clk,
                             uint8_t prediv_clk, struct hes_fan_pwm_clock *out)
{
	if (!out)
		return false;
	*out = (struct hes_fan_pwm_clock){ 0 };
	if (type != 0x13U || subtype != HES_PMIC_SUB_LPG_STD ||
	    (size_clk & 0xF8U) != 0U || (prediv_clk & 0x98U) != 0U)
		return false;

	out->selector = size_clk & 3U;
	out->bits = (size_clk & 4U) ? 9U : 6U;
	out->exponent = prediv_clk & 7U;
	switch (out->selector) {
	case 1U: out->source_hz = 1024U; break;
	case 2U: out->source_hz = 32768U; break;
	case 3U: out->source_hz = 19200000U; break;
	}
	switch (prediv_clk >> 5) {
	case 0U: out->prediv = 1U; break;
	case 1U: out->prediv = 3U; break;
	case 2U: out->prediv = 5U; break;
	case 3U: out->prediv = 6U; break;
	}
	return true;
}

bool hes_pmic_pwm_is_valid(uint8_t type, uint8_t subtype)
{
	if (type != HES_PMIC_TYPE_LPG_0B && type != HES_PMIC_TYPE_LPG_02)
		return false;
	return subtype == HES_PMIC_SUB_LPG_STD ||
	       subtype == HES_PMIC_SUB_LPG_HIRES ||
	       subtype == HES_PMIC_SUB_LPG_V2;
}

size_t hes_pmic_pwm_build_25khz(uint8_t type, uint8_t subtype, uint32_t duty_pct,
                                struct hes_spmi_reg_write *out, size_t cap)
{
	if (!out || !hes_pmic_pwm_is_valid(type, subtype) || duty_pct > 100U)
		return 0U;

	if (duty_pct == 0U) {
		if (cap < 4U)
			return 0U;
		out[0] = (struct hes_spmi_reg_write){ HES_PMIC_PWM_ENABLE_CTL, 0x00U };
		out[1] = (struct hes_spmi_reg_write){ HES_PMIC_PWM_VALUE_LSB,  0x00U };
		out[2] = (struct hes_spmi_reg_write){ HES_PMIC_PWM_VALUE_MSB,  0x00U };
		out[3] = (struct hes_spmi_reg_write){ HES_PMIC_PWM_SYNC,       0x01U };
		return 4U;
	}

	if (cap < 7U)
		return 0U;

	/*
	 * Clock/resolution notes (19.2 MHz base clock, prediv bits [6:5], exp bits [2:0]):
	 *   - Hi-res / v2 (subtype 0x0C / 0x11): 8-bit (256 steps), prediv=1 (/3), exp=0 (/1)
	 *     -> 19.2 MHz / (3 * 1 * 256) = 25.000 kHz exact.
	 *   - Standard 6/9-bit (subtype 0x0B): 9-bit (512 steps, size_clk=0x13), prediv=0 (/1), exp=0 (/1)
	 *     -> 19.2 MHz / (1 * 1 * 512) = 37.500 kHz (closest standard mode above 25 kHz; confirm
	 *     against live bootloader default 0x41..0x47 via hes-fan=1 census before active writes).
	 */
	const bool hi_res = (subtype == HES_PMIC_SUB_LPG_HIRES || subtype == HES_PMIC_SUB_LPG_V2);
	const uint8_t size_clk   = hi_res ? 0x03U : 0x13U;
	const uint8_t prediv_clk = hi_res ? (1U << 5) : 0x00U;
	const uint32_t max_val   = hi_res ? 255U : 511U;
	const uint32_t pwm_val   = (duty_pct * max_val + 50U) / 100U;

	out[0] = (struct hes_spmi_reg_write){ HES_PMIC_LPG_SIZE_CLK,   size_clk };
	out[1] = (struct hes_spmi_reg_write){ HES_PMIC_LPG_PREDIV_CLK, prediv_clk };
	out[2] = (struct hes_spmi_reg_write){ HES_PMIC_PWM_TYPE_CFG,   HES_PMIC_PWM_GLITCH_REMOVAL };
	out[3] = (struct hes_spmi_reg_write){ HES_PMIC_PWM_VALUE_LSB,  (uint8_t)(pwm_val & 0xFFU) };
	out[4] = (struct hes_spmi_reg_write){ HES_PMIC_PWM_VALUE_MSB,  (uint8_t)((pwm_val >> 8) & 0xFFU) };
	out[5] = (struct hes_spmi_reg_write){ HES_PMIC_PWM_ENABLE_CTL, HES_PMIC_PWM_EN_BITS };
	out[6] = (struct hes_spmi_reg_write){ HES_PMIC_PWM_SYNC,       0x01U };
	return 7U;
}
