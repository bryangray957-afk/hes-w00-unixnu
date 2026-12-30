/* SPDX-License-Identifier: BSD-2-Clause-Patent */
/*
 * Honor WIN Tablet (HES-W00 / HNHES-Q, SM8850P / CanoeP v2)
 * DPU v13.0, Apps SMMU v500, Command-Mode VBlank IRQ, DSI v2.10 DCS, and
 * 14-bit Backlight pure freestanding C11 helpers.
 *
 * All timing-switch DCS sequences extracted directly from HES-W00 live
 * dtbo_1_match.dtb node qcom,mdss_dsi_260_494_8p4_dphy_cmd_ver_002.
 */
#include "HesDpuProto.h"

/* Exact qcom,mdss-dsi-timing-switch-command tables (all 0x15 short writes, LP mode). */
static const struct hes_dcs_short_cmd kHesCmd240Hz[] = {
	{ 0xF1U, 0xAEU }, { 0xFEU, 0x00U }, { 0x2FU, 0x00U }, { 0xFEU, 0x40U },
	{ 0x07U, 0x00U }, { 0x08U, 0x28U }, { 0xFEU, 0x72U }, { 0x43U, 0x09U },
	{ 0x44U, 0x48U }, { 0xFEU, 0x71U }, { 0x62U, 0x00U }, { 0xFBU, 0xAAU },
	{ 0xFEU, 0x00U },
};

static const struct hes_dcs_short_cmd kHesCmd185Hz[] = {
	{ 0xF1U, 0xAEU }, { 0xFEU, 0x00U }, { 0x2FU, 0x05U }, { 0xFEU, 0x40U },
	{ 0x0DU, 0x00U }, { 0x0EU, 0x40U }, { 0xFEU, 0x72U }, { 0x49U, 0x09U },
	{ 0x4AU, 0x60U }, { 0xFEU, 0x71U }, { 0x62U, 0x00U }, { 0xFBU, 0xAAU },
	{ 0xFEU, 0x00U },
};

static const struct hes_dcs_short_cmd kHesCmd165Hz[] = {
	{ 0xF1U, 0xAEU }, { 0xFEU, 0x00U }, { 0x2FU, 0x05U }, { 0xFEU, 0x40U },
	{ 0x0DU, 0x01U }, { 0x0EU, 0x60U }, { 0xFEU, 0x72U }, { 0x49U, 0x0AU },
	{ 0x4AU, 0x80U }, { 0xFEU, 0x71U }, { 0x62U, 0x01U }, { 0xFBU, 0xAAU },
	{ 0xFEU, 0x00U },
};

static const struct hes_dcs_short_cmd kHesCmd120Hz[] = {
	{ 0xF1U, 0xAEU }, { 0xFEU, 0x00U }, { 0x2FU, 0x06U }, { 0xFEU, 0x40U },
	{ 0x10U, 0x04U }, { 0x11U, 0xF0U }, { 0xFEU, 0x72U }, { 0x4FU, 0x0EU },
	{ 0x50U, 0x10U }, { 0xFEU, 0x61U }, { 0x1CU, 0x14U }, { 0xFEU, 0x71U },
	{ 0x62U, 0x00U }, { 0xFBU, 0xAAU }, { 0xFEU, 0x00U },
};

static const struct hes_dcs_short_cmd kHesCmd90Hz[] = {
	{ 0xF1U, 0xAEU }, { 0xFEU, 0x00U }, { 0x2FU, 0x06U }, { 0xFEU, 0x40U },
	{ 0x10U, 0x09U }, { 0x11U, 0xA0U }, { 0xFEU, 0x72U }, { 0x4FU, 0x12U },
	{ 0x50U, 0xC0U }, { 0xFEU, 0x61U }, { 0x1CU, 0x1AU }, { 0xFEU, 0x71U },
	{ 0x62U, 0x02U }, { 0xFBU, 0xAAU }, { 0xFEU, 0x00U },
};

static const struct hes_dcs_short_cmd kHesCmd60Hz[] = {
	{ 0xF1U, 0xAEU }, { 0xFEU, 0x00U }, { 0x2FU, 0x07U }, { 0xFEU, 0x40U },
	{ 0x13U, 0x13U }, { 0x14U, 0x00U }, { 0xFEU, 0x72U }, { 0x55U, 0x0EU },
	{ 0x56U, 0x10U }, { 0xFEU, 0x71U }, { 0x62U, 0x00U }, { 0xFBU, 0xAAU },
	{ 0xFEU, 0x00U },
};

static const struct hes_panel_timing_cmds kHesPanelTimings[6] = {
	{ 240U, 3U, (uint8_t)(sizeof(kHesCmd240Hz) / sizeof(kHesCmd240Hz[0])), kHesCmd240Hz },
	{ 185U, 4U, (uint8_t)(sizeof(kHesCmd185Hz) / sizeof(kHesCmd185Hz[0])), kHesCmd185Hz },
	{ 165U, 5U, (uint8_t)(sizeof(kHesCmd165Hz) / sizeof(kHesCmd165Hz[0])), kHesCmd165Hz },
	{ 120U, 1U, (uint8_t)(sizeof(kHesCmd120Hz) / sizeof(kHesCmd120Hz[0])), kHesCmd120Hz },
	{  90U, 2U, (uint8_t)(sizeof(kHesCmd90Hz)  / sizeof(kHesCmd90Hz[0])),  kHesCmd90Hz  },
	{  60U, 0U, (uint8_t)(sizeof(kHesCmd60Hz)  / sizeof(kHesCmd60Hz[0])),  kHesCmd60Hz  },
};

const struct hes_panel_timing_cmds *
hes_panel_timing_for_hz(uint32_t hz)
{
	for (unsigned i = 0U; i < 6U; ++i) {
		if (kHesPanelTimings[i].hz == hz) {
			return &kHesPanelTimings[i];
		}
	}
	return NULL;
}

bool
hes_panel_hz_supported(uint32_t hz)
{
	return hes_panel_timing_for_hz(hz) != NULL;
}

uint64_t
hes_dpu_smmu_leaf(uint64_t pa)
{
	return (pa & 0xFFFFFFFFF000ULL) | 3ULL | (1ULL << 10) | (2ULL << 8) |
	       (1ULL << 6) | (1ULL << 11) | (3ULL << 53);
}

uint64_t
hes_dpu_smmu_l1_block(uint64_t pa_1g)
{
	return (pa_1g & 0xFFFFC0000000ULL) | 1ULL | (1ULL << 10) | (2ULL << 8) |
	       (1ULL << 6) | (1ULL << 11) | (3ULL << 53);
}

bool
hes_dpu_validate_vig_pair(uint32_t width, uint32_t height, uint32_t stride,
                          uint32_t panel_pa, const struct hes_dpu_vig_regs vig[2])
{
	if (!vig || width == 0U || (width & 1U) != 0U || height == 0U || stride < width * 4U) {
		return false;
	}
	const uint32_t half_w = width / 2U;
	const uint32_t want_size = (height << 16) | half_w;
	for (unsigned p = 0U; p < 2U; ++p) {
		if (vig[p].addr != panel_pa) return false;
		if ((vig[p].stride & 0xFFFFU) != (stride & 0xFFFFU)) return false;
		if (vig[p].size != want_size) return false;
		if (vig[p].xy != p * half_w) return false;
	}
	return true;
}

int
hes_dpu_pick_active_ctl(const struct hes_dpu_ctl_regs ctls[HES_DPU_CTL_COUNT])
{
	if (!ctls) return -1;
	int best = -1;
	uint32_t best_score = 0U;
	for (int c = 0; c < (int)HES_DPU_CTL_COUNT; ++c) {
		if (ctls[c].top == 0xFFFFFFFFU && ctls[c].intf_active == 0xFFFFFFFFU) continue;
		uint32_t score = 0U;
		if ((ctls[c].fetch_active & HES_DPU_FETCH_VIG01_MASK) == HES_DPU_FETCH_VIG01_MASK) {
			score += 1000U;
		} else if ((ctls[c].fetch_active & HES_DPU_FETCH_VIG01_MASK) != 0U) {
			score += 400U;
		}
		if (ctls[c].intf_active != 0U && ctls[c].intf_active != 0xFFFFFFFFU) score += 500U;
		if (ctls[c].layer0 != 0U && ctls[c].layer0 != 0xFFFFFFFFU) score += 100U;
		if (ctls[c].layer1 != 0U && ctls[c].layer1 != 0xFFFFFFFFU) score += 100U;
		if (ctls[c].top != 0U && ctls[c].top != 0xFFFFFFFFU) score += 50U;
		if (score > best_score) {
			best_score = score;
			best = c;
		}
	}
	return best;
}

uint32_t
hes_dpu_find_smr_bank(const uint32_t *smrs, const uint32_t *s2crs,
                      uint32_t nsmr, uint32_t ncb, uint16_t sid,
                      uint32_t *out_smr_idx, uint32_t *out_s2cr)
{
	if (!smrs || !s2crs || nsmr == 0U || ncb == 0U) return ~0U;
	if (nsmr > 128U) nsmr = 128U;
	uint32_t found_idx = ~0U;
	uint32_t found_s2cr = 0U;
	for (uint32_t i = 0U; i < nsmr; ++i) {
		uint32_t smr = smrs[i];
		if ((smr >> 31) == 0U) continue;
		uint32_t mask = (smr >> 16) & 0x7FFFU;
		uint32_t id   = smr & 0x7FFFU;
		if ((((uint32_t)sid ^ id) & ~mask & 0x7FFFU) == 0U) {
			if (found_idx != ~0U) return ~0U;
			found_idx  = i;
			found_s2cr = s2crs[i];
		}
	}
	if (found_idx == ~0U) return ~0U;
	uint32_t type = (found_s2cr >> 16) & 3U;
	uint32_t bank = found_s2cr & 0xFFU;
	if (type != 0U || bank >= ncb) return ~0U;
	if (out_smr_idx) *out_smr_idx = found_idx;
	if (out_s2cr)    *out_s2cr    = found_s2cr;
	return bank;
}

uint32_t
hes_dpu_pick_free_bank(const uint32_t *smrs, const uint32_t *s2crs,
                       uint32_t nsmr, const uint32_t *cb_sctlr, uint32_t ncb)
{
	if (!smrs || !s2crs || !cb_sctlr || nsmr == 0U || ncb < 3U) return ~0U;
	if (nsmr > 128U) nsmr = 128U;
	if (ncb > 128U)  ncb  = 128U;
	uint64_t used[2] = { 0ULL, 0ULL };
	for (uint32_t i = 0U; i < nsmr; ++i) {
		if ((smrs[i] & 0x80000000U) == 0U) continue;
		if (((s2crs[i] >> 16) & 3U) != 0U) continue;
		uint32_t cb = s2crs[i] & 127U;
		used[cb / 64U] |= (1ULL << (cb % 64U));
	}
	for (uint32_t b = ncb - 1U; b-- > 1U;) {
		if (((used[b / 64U] >> (b % 64U)) & 1ULL) != 0ULL) continue;
		if ((cb_sctlr[b] & 1U) != 0U) continue;
		return b;
	}
	return ~0U;
}

uint32_t
hes_dpu_pt_total_pages(void)
{
	return HES_DPU_PT_TOTAL_PAGES;
}

bool
hes_dpu_pt_init_tables(uint64_t *pt_va, uint64_t pt_pa, uint32_t panel_pa)
{
	if (!pt_va || pt_pa == 0ULL || (pt_pa & 0xFFFULL) != 0ULL) {
		return false;
	}
	const uint32_t slot_l1_idx  = HES_DPU_SLOT_BASE >> 30;  /* 1: 0x40000000..0x7FFFFFFF */
	const uint32_t panel_l1_idx = panel_pa >> 30;           /* 3: 0xC0000000..0xFFFFFFFF */
	if (slot_l1_idx == panel_l1_idx || slot_l1_idx == 2U || panel_l1_idx >= 64U) {
		return false;
	}
	const uint32_t slot_l3 = HES_DPU_SLOTS * HES_DPU_SLOT_L3_PER_SLOT; /* 64 */
	const uint32_t slot_l2_idx = (HES_DPU_SLOT_BASE >> 21) & 0x1FFU;   /* 0 */
	if (slot_l2_idx + slot_l3 > 512U) {
		return false;
	}
	const size_t n_u64 = (size_t)HES_DPU_PT_TOTAL_PAGES * 512U;
	for (size_t i = 0U; i < n_u64; ++i) {
		pt_va[i] = 0ULL;
	}
	uint64_t *l1       = pt_va + 0U;
	uint64_t *l2_slots = pt_va + 512U;
	l1[slot_l1_idx]  = (pt_pa + 0x1000ULL) | 3ULL;
	l1[2U]           = hes_dpu_smmu_l1_block(0x80000000ULL);
	l1[panel_l1_idx] = hes_dpu_smmu_l1_block((uint64_t)panel_l1_idx << 30);
	for (uint32_t k = 0U; k < slot_l3; ++k) {
		l2_slots[slot_l2_idx + k] =
		    (pt_pa + (uint64_t)(HES_DPU_PT_L3_FIRST_PAGE + k) * 0x1000ULL) | 3ULL;
	}
	return true;
}

uint32_t
hes_dpu_pt_map_slot(uint64_t *pt_va, unsigned slot, const uint64_t *pages, unsigned count)
{
	if (!pt_va || !pages || slot >= HES_DPU_SLOTS || count == 0U || count > HES_DPU_SLOT_PAGES) {
		return 0U;
	}
	uint64_t *l3 = pt_va + (size_t)(HES_DPU_PT_L3_FIRST_PAGE + slot * HES_DPU_SLOT_L3_PER_SLOT) * 512U;
	for (unsigned i = 0U; i < HES_DPU_SLOT_PAGES; ++i) {
		if (i < count && (pages[i] & 0xFFFULL) != 0ULL) {
			return 0U;
		}
		l3[i] = (i < count) ? hes_dpu_smmu_leaf(pages[i]) : 0ULL;
	}
	return HES_DPU_SLOT_BASE + (uint32_t)slot * HES_DPU_SLOT_BYTES;
}

uint32_t
hes_dpu_vsync_mode_mask(uint32_t mode)
{
	switch (mode) {
	case HES_DPU_VSYNC_MODE_RD_PTR:    return HES_DPU_TEAR_IRQ_RD_PTR;
	case HES_DPU_VSYNC_MODE_AR_DONE:   return HES_DPU_TEAR_IRQ_AR_DONE;
	case HES_DPU_VSYNC_MODE_TE_ASSERT: return HES_DPU_TEAR_IRQ_TE_ASSERT;
	case HES_DPU_VSYNC_MODE_WR_PTR:    return HES_DPU_TEAR_IRQ_WR_PTR;
	default:                           return 0U;
	}
}

uint32_t
hes_dpu_vsync_rdptr_cfg_sanitize_v2(uint32_t cur_cfg, uint32_t tear_init,
                                    uint32_t sync_height, uint32_t panel_height)
{
	const uint32_t cfg  = cur_cfg & 0xFFFFU;
	const uint32_t init = tear_init & 0xFFFFU;
	const uint32_t sh   = sync_height & 0xFFFFU;
	const uint32_t h    = (panel_height > 0U && panel_height <= 0xFFFEU) ? panel_height : HES_PANEL_HEIGHT;
	if (init >= 1U) {
		const uint32_t want  = (init < 0xFFFFU) ? (init + 1U) : init;
		const uint32_t upper = (sh > init) ? sh
		                                   : ((init <= 0xFFEFU) ? (init + 16U) : 0xFFFFU);
		if (cfg >= want && cfg <= upper) {
			return cfg;
		}
		return want;
	}
	const uint32_t upper = (sh >= 1U) ? sh : (h + 1U);
	if (cfg >= 1U && cfg <= upper) {
		return cfg;
	}
	return 1U;
}

void
hes_dpu_vsync_stats_init(struct hes_dpu_vsync_stats *s, uint32_t mode, uint32_t storm_limit)
{
	if (!s) return;
	s->mode            = mode;
	s->target_mask     = hes_dpu_vsync_mode_mask(mode);
	s->storm_limit     = storm_limit ? storm_limit : HES_DPU_VSYNC_IRQ_STORM_LIMIT;
	s->spurious_streak = 0U;
	s->spurious_total  = 0U;
	s->storm_tripped   = 0U;
	s->dt_samples      = 0U;
	s->dt_last_us      = 0U;
	s->dt_min_us       = 0xFFFFFFFFU;
	s->dt_max_us       = 0U;
	s->count           = 0ULL;
	s->last_abs        = 0ULL;
	s->last_cont       = 0ULL;
	s->last_frame      = 0U;
	s->last_rdptr      = 0U;
	s->last_raw_st     = 0U;
}

void
hes_dpu_vsync_stats_on_wake(struct hes_dpu_vsync_stats *s)
{
	if (!s) return;
	s->last_abs        = 0ULL;
	s->last_cont       = 0ULL;
	s->spurious_streak = 0U;
}

enum hes_dpu_vsync_isr_action
hes_dpu_vsync_stats_step(struct hes_dpu_vsync_stats *s, uint32_t raw_st,
                         uint64_t abs_now, uint64_t cont_now, uint64_t ticks_per_sec,
                         uint32_t frame, uint32_t rdptr)
{
	if (!s) return HES_DPU_VSYNC_ACT_NONE;
	s->last_raw_st = raw_st;
	if ((raw_st & s->target_mask) != 0U) {
		s->spurious_streak = 0U;
		if (s->last_cont != 0ULL && cont_now > s->last_cont && ticks_per_sec != 0ULL) {
			uint64_t dt_us = ((cont_now - s->last_cont) * 1000000ULL) / ticks_per_sec;
			uint32_t d = (dt_us > 0xFFFFFFFFULL) ? 0xFFFFFFFFU : (uint32_t)dt_us;
			s->dt_last_us = d;
			if (d < s->dt_min_us) s->dt_min_us = d;
			if (d > s->dt_max_us) s->dt_max_us = d;
			s->dt_samples++;
		}
		s->count++;
		s->last_abs   = abs_now;
		s->last_cont  = cont_now;
		s->last_frame = frame;
		s->last_rdptr = rdptr;
		return HES_DPU_VSYNC_ACT_VBLANK;
	}
	s->spurious_total++;
	s->spurious_streak++;
	if (s->spurious_streak >= s->storm_limit) {
		s->storm_tripped = 1U;
		return HES_DPU_VSYNC_ACT_STORM;
	}
	return HES_DPU_VSYNC_ACT_SPURIOUS;
}

void
hes_dpu_vsync_stats_to_snap(const struct hes_dpu_vsync_stats *s, struct hes_dpu_vsync_snap *out)
{
	if (!out) return;
	if (!s) {
		out->abs_time = 0ULL;
		out->cont_time = 0ULL;
		out->count = 0ULL;
		out->frame = 0U;
		out->rdptr = 0U;
		out->dt_last_us = 0U;
		out->dt_min_us = 0U;
		out->dt_max_us = 0U;
		out->spurious = 0U;
		out->storm_tripped = 0U;
		return;
	}
	out->abs_time      = s->last_abs;
	out->cont_time     = s->last_cont;
	out->count         = s->count;
	out->frame         = s->last_frame;
	out->rdptr         = s->last_rdptr;
	out->dt_last_us    = s->dt_last_us;
	out->dt_min_us     = (s->dt_samples > 0U) ? s->dt_min_us : 0U;
	out->dt_max_us     = s->dt_max_us;
	out->spurious      = s->spurious_total;
	out->storm_tripped = s->storm_tripped;
}

uint32_t
hes_dsi_pack_dcs_short(uint8_t vc, uint8_t reg, uint8_t val, bool last)
{
	const uint32_t dtype = ((uint32_t)(vc & 3U) << 6) | 0x15U;
	const uint32_t b3 = last ? 0x80U : 0U;
	return (uint32_t)reg | ((uint32_t)val << 8) | (dtype << 16) | (b3 << 24);
}

uint32_t
hes_dsi_cmd_dma_ctrl_val(uint32_t saved, bool lp_mode)
{
	uint32_t v = (saved & ~(HES_DSI_DMA_BROADCAST | (1U << 30) | (1U << 29) | (1U << 24) | HES_DSI_DMA_LOW_POWER)) |
	             HES_DSI_DMA_EMBEDDED;
	if (lp_mode) {
		v |= HES_DSI_DMA_LOW_POWER;
	}
	return v;
}

size_t
hes_dsi_build_dcs_bl_14bit(uint16_t level_14bit, uint8_t out_pkt[8])
{
	if (!out_pkt) return 0U;
	if (level_14bit > HES_BL_DBV_MAX) level_14bit = HES_BL_DBV_MAX;
	/* Qualcomm DSI v2.10 embedded long packet header (0x39, WC=3, LAST|LONG=0xC0)
	 * Payload: 0x51, big-endian 14-bit DBV (qcom,mdss-dsi-bl-inverted-dbv). */
	out_pkt[0] = 0x03U;
	out_pkt[1] = 0x00U;
	out_pkt[2] = 0x39U;
	out_pkt[3] = 0xC0U;
	out_pkt[4] = 0x51U;
	out_pkt[5] = (uint8_t)((level_14bit >> 8) & 0x3FU);
	out_pkt[6] = (uint8_t)(level_14bit & 0xFFU);
	out_pkt[7] = 0xFFU;
	return 8U;
}

uint16_t
hes_bl_nits_to_dbv(int32_t fixed_nits_16_16, uint32_t max_nits)
{
	if (fixed_nits_16_16 <= 0) return 0U;
	if (max_nits == 0U) max_nits = HES_BL_NITS_MAX;
	uint64_t n = (uint64_t)(uint32_t)fixed_nits_16_16;
	uint64_t max_q = (uint64_t)max_nits << 16;
	if (n >= max_q) return HES_BL_DBV_MAX;
	uint64_t lvl = (n * (uint64_t)HES_BL_DBV_MAX + (max_q >> 1)) / max_q;
	if (lvl < HES_BL_DBV_MIN) lvl = HES_BL_DBV_MIN;
	if (lvl > HES_BL_DBV_MAX) lvl = HES_BL_DBV_MAX;
	return (uint16_t)lvl;
}

uint16_t
hes_bl_millinits_to_dbv(int32_t milli_nits, uint32_t max_nits)
{
	if (milli_nits <= 0) return 0U;
	if (max_nits == 0U) max_nits = HES_BL_NITS_MAX;
	uint64_t max_m = (uint64_t)max_nits * 1000ULL;
	if ((uint64_t)milli_nits >= max_m) return HES_BL_DBV_MAX;
	uint64_t lvl = ((uint64_t)milli_nits * (uint64_t)HES_BL_DBV_MAX + (max_m >> 1)) / max_m;
	if (lvl < HES_BL_DBV_MIN) lvl = HES_BL_DBV_MIN;
	if (lvl > HES_BL_DBV_MAX) lvl = HES_BL_DBV_MAX;
	return (uint16_t)lvl;
}

uint16_t
hes_bl_slider_to_dbv(int32_t fixed_frac_16_16, uint32_t max_nits)
{
	if (fixed_frac_16_16 <= 0) return 0U;
	if (max_nits == 0U) max_nits = HES_BL_NITS_MAX;
	uint32_t f = (uint32_t)fixed_frac_16_16;
	if (f > 0x10000U) f = 0x10000U;
	const uint32_t knots[5] = { HES_BL_NITS_MIN, 35U, HES_BL_NITS_MID, 300U, max_nits };
	uint32_t seg = (f == 0x10000U) ? 3U : (f >> 14);
	uint32_t rem = (f == 0x10000U) ? 0x4000U : (f & 0x3FFFU);
	uint64_t n0 = (uint64_t)knots[seg] << 16;
	uint64_t n1 = (uint64_t)knots[seg + 1U] << 16;
	uint64_t nits_q = n0 + ((n1 - n0) * (uint64_t)rem) / 0x4000ULL;
	return hes_bl_nits_to_dbv((int32_t)nits_q, max_nits);
}
