/* SPDX-License-Identifier: BSD-2-Clause-Patent */
/*
 * Host ASan+UBSan unit test for HES-W00 DPU 13.0 protocol helpers,
 * 240 Hz DCS timing-switch tables, 14-bit inverted DBV backlight packets,
 * Apps SMMU v500 66-page tables, Command-Mode VBlank IRQ stats, and
 * 240 Hz EDID 1.4 + DisplayID 2.0 generation.
 */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../package/HesDpuDisplay/HesDpuProto.h"
#include "../package/BaldurGopDisplay/BaldurPanelModeData.h"

static void test_timing_tables(void)
{
	const uint32_t rates[] = { 240U, 185U, 165U, 120U, 90U, 60U };
	const uint8_t  counts[] = { 13U, 13U, 13U, 15U, 15U, 13U };
	const uint8_t  idxs[]   = {  3U,  4U,  5U,  1U,  2U,  0U };
	for (unsigned i = 0U; i < 6U; ++i) {
		assert(hes_panel_hz_supported(rates[i]));
		const struct hes_panel_timing_cmds *t = hes_panel_timing_for_hz(rates[i]);
		assert(t != NULL);
		assert(t->hz == rates[i]);
		assert(t->timing_idx == idxs[i]);
		assert(t->count == counts[i]);
		assert(t->cmds[0].reg == 0xF1U && t->cmds[0].val == 0xAEU);
		assert(t->cmds[t->count - 1U].reg == 0xFEU && t->cmds[t->count - 1U].val == 0x00U);
	}
	assert(!hes_panel_hz_supported(144U));
	assert(!hes_panel_hz_supported(0U));
	/* Verify 240 Hz critical register sequence */
	const struct hes_panel_timing_cmds *t240 = hes_panel_timing_for_hz(240U);
	assert(t240->cmds[2].reg == 0x2FU && t240->cmds[2].val == 0x00U);
	assert(t240->cmds[4].reg == 0x07U && t240->cmds[4].val == 0x00U);
	assert(t240->cmds[5].reg == 0x08U && t240->cmds[5].val == 0x28U);
	assert(t240->cmds[7].reg == 0x43U && t240->cmds[7].val == 0x09U);
	assert(t240->cmds[8].reg == 0x44U && t240->cmds[8].val == 0x48U);
	printf("[PASS] timing tables (6/6 modes, 240Hz exact DCS)\n");
}

static void test_dsi_and_backlight(void)
{
	uint32_t pkt = hes_dsi_pack_dcs_short(0U, 0x2FU, 0x00U, true);
	assert(pkt == 0x8015002FU);

	uint32_t lp = hes_dsi_cmd_dma_ctrl_val(0xFFFFFFFFU, true);
	assert((lp & HES_DSI_DMA_EMBEDDED) != 0U);
	assert((lp & HES_DSI_DMA_LOW_POWER) != 0U);
	assert((lp & HES_DSI_DMA_BROADCAST) == 0U);

	uint32_t hs = hes_dsi_cmd_dma_ctrl_val(0xFFFFFFFFU, false);
	assert((hs & HES_DSI_DMA_EMBEDDED) != 0U);
	assert((hs & HES_DSI_DMA_LOW_POWER) == 0U);

	uint8_t bl[8] = { 0 };
	assert(hes_dsi_build_dcs_bl_14bit(0x2ABCU, bl) == 8U);
	assert(bl[0] == 0x03U && bl[1] == 0x00U && bl[2] == 0x39U && bl[3] == 0xC0U);
	assert(bl[4] == 0x51U && bl[5] == 0x2AU && bl[6] == 0xBCU && bl[7] == 0xFFU);

	assert(hes_dsi_build_dcs_bl_14bit(0xFFFFU, bl) == 8U);
	assert(bl[5] == 0x3FU && bl[6] == 0xFFU);

	assert(hes_bl_nits_to_dbv(0, 460U) == 0U);
	assert(hes_bl_nits_to_dbv(1, 460U) == HES_BL_DBV_MIN);
	assert(hes_bl_nits_to_dbv((int32_t)(460U << 16), 460U) == HES_BL_DBV_MAX);
	assert(hes_bl_millinits_to_dbv(230000, 460U) == 0x2000U);
	assert(hes_bl_slider_to_dbv(0, 460U) == 0U);
	assert(hes_bl_slider_to_dbv(0x10000, 460U) == HES_BL_DBV_MAX);
	uint16_t mid = hes_bl_slider_to_dbv(0x8000, 460U);
	assert(mid > 0x1000U && mid < 0x1800U);
	printf("[PASS] DSI v2.10 packet builders & 14-bit BL curve\n");
}

static void test_smmu_and_vig(void)
{
	struct hes_dpu_vig_regs vig[2] = {
		{ HES_SPLASH_FB_PA, HES_PANEL_STRIDE, (HES_PANEL_HEIGHT << 16) | 720U, 0U },
		{ HES_SPLASH_FB_PA, HES_PANEL_STRIDE, (HES_PANEL_HEIGHT << 16) | 720U, 720U },
	};
	assert(hes_dpu_validate_vig_pair(1440U, 2304U, 5760U, HES_SPLASH_FB_PA, vig));
	vig[1].xy = 0U;
	assert(!hes_dpu_validate_vig_pair(1440U, 2304U, 5760U, HES_SPLASH_FB_PA, vig));

	struct hes_dpu_ctl_regs ctls[HES_DPU_CTL_COUNT];
	memset(ctls, 0, sizeof(ctls));
	ctls[0].fetch_active = 0x30000U;
	ctls[0].intf_active  = 0x2U;
	ctls[0].layer0       = 1U;
	assert(hes_dpu_pick_active_ctl(ctls) == 0);

	uint32_t smrs[8] = { 0 };
	uint32_t s2crs[8] = { 0 };
	uint32_t sctlrs[16] = { 0 };
	smrs[2] = 0x80000800U;
	s2crs[2] = 2U; /* CB2 */
	sctlrs[2] = 1U;
	uint32_t idx = 0U, s2cr = 0U;
	assert(hes_dpu_find_smr_bank(smrs, s2crs, 8U, 16U, 0x0800U, &idx, &s2cr) == 2U);
	assert(idx == 2U && s2cr == 2U);
	assert(hes_dpu_pick_free_bank(smrs, s2crs, 8U, sctlrs, 16U) == 14U);

	const uint32_t pages = hes_dpu_pt_total_pages();
	assert(pages == 66U);
	uint64_t *pt = (uint64_t *)calloc((size_t)pages * 512U, sizeof(uint64_t));
	assert(pt != NULL);
	assert(hes_dpu_pt_init_tables(pt, 0x90000000ULL, HES_SPLASH_FB_PA));
	assert((pt[1] & 0xFFFFFFFFF000ULL) == 0x90001000ULL && (pt[1] & 3ULL) == 3ULL);
	assert(pt[2] == hes_dpu_smmu_l1_block(0x80000000ULL));
	assert(pt[3] == hes_dpu_smmu_l1_block(0xC0000000ULL));

	uint64_t sample_pages[4] = { 0xA0000000ULL, 0xA0001000ULL, 0xA0002000ULL, 0xA0003000ULL };
	assert(hes_dpu_pt_map_slot(pt, 0U, sample_pages, 4U) == 0x40000000U);
	assert(hes_dpu_pt_map_slot(pt, 3U, sample_pages, 4U) == 0x46000000U);
	assert(hes_dpu_pt_map_slot(pt, 4U, sample_pages, 4U) == 0U);
	sample_pages[1] |= 0x100ULL;
	assert(hes_dpu_pt_map_slot(pt, 1U, sample_pages, 4U) == 0U);
	free(pt);
	printf("[PASS] SMMU 66-page L1[1]/L1[2]/L1[3] & 1440x2304 VIG validation\n");
}

static void test_vsync_irq(void)
{
	assert(hes_dpu_vsync_mode_mask(HES_DPU_VSYNC_MODE_RD_PTR) == HES_DPU_TEAR_IRQ_RD_PTR);
	assert(hes_dpu_vsync_rdptr_cfg_sanitize_v2(1U, 2304U, 0xFFF0U, 2304U) == 2305U);
	assert(hes_dpu_vsync_rdptr_cfg_sanitize_v2(2305U, 2304U, 0xFFF0U, 2304U) == 2305U);

	struct hes_dpu_vsync_stats s;
	struct hes_dpu_vsync_snap snap;
	hes_dpu_vsync_stats_init(&s, HES_DPU_VSYNC_MODE_RD_PTR, 3U);
	assert(hes_dpu_vsync_stats_step(&s, HES_DPU_TEAR_IRQ_RD_PTR, 100ULL, 100ULL, 19200000ULL, 10U, 2305U) == HES_DPU_VSYNC_ACT_VBLANK);
	assert(hes_dpu_vsync_stats_step(&s, HES_DPU_TEAR_IRQ_RD_PTR, 80100ULL, 80100ULL, 19200000ULL, 11U, 2305U) == HES_DPU_VSYNC_ACT_VBLANK);
	hes_dpu_vsync_stats_to_snap(&s, &snap);
	assert(snap.count == 2ULL && snap.dt_last_us == 4166U && snap.storm_tripped == 0U);

	assert(hes_dpu_vsync_stats_step(&s, 0U, 0ULL, 0ULL, 19200000ULL, 0U, 0U) == HES_DPU_VSYNC_ACT_SPURIOUS);
	assert(hes_dpu_vsync_stats_step(&s, 0U, 0ULL, 0ULL, 19200000ULL, 0U, 0U) == HES_DPU_VSYNC_ACT_SPURIOUS);
	assert(hes_dpu_vsync_stats_step(&s, 0U, 0ULL, 0ULL, 19200000ULL, 0U, 0U) == HES_DPU_VSYNC_ACT_STORM);
	hes_dpu_vsync_stats_to_snap(&s, &snap);
	assert(snap.storm_tripped == 1U && snap.spurious == 3U);
	printf("[PASS] command-mode VBlank IRQ stats & storm guard (240Hz dt=4166us)\n");
}

static void test_edid_240hz(void)
{
	assert(BALDUR_PANEL_MODE_COUNT == 6U);
	assert(baldur_panel_mode_id(240U) == BALDUR_PANEL_ID_240HZ);
	assert(baldur_panel_mode_id(120U) == BALDUR_PANEL_ID_120HZ);
	assert(baldur_panel_mode_index_by_id(BALDUR_PANEL_ID_120HZ) == 3);

	const uint32_t dims[2][2] = { { 1440U, 2304U }, { 2304U, 1440U } };
	const uint8_t uuid[16] = { 1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16 };
	for (unsigned d = 0U; d < 2U; ++d) {
		uint32_t td[20] = { 0 };
		assert(baldur_panel_fill_ioav_timing(dims[d][0], dims[d][1], 240U, td));
		assert(td[14] == (240U << 16));

		uint8_t edid[256] = { 0 };
		assert(baldur_panel_build_edid(edid, dims[d][0], dims[d][1], 113U, 181U, uuid,
		                               BALDUR_PANEL_MODE_ALL_MASK, 240U));
		assert(edid[90 + 6] == 240U);
		for (unsigned blk = 0U; blk < 2U; ++blk) {
			unsigned sum = 0U;
			for (unsigned i = 0U; i < 128U; ++i) sum += edid[blk * 128U + i];
			assert((sum & 0xFFU) == 0U);
		}
		/* DisplayID 2.0 section checksum */
		const uint8_t *x = edid + 128;
		const unsigned didEnd = 5U + (unsigned)x[2];
		assert(didEnd == 107U && didEnd < 127U);
		unsigned dsum = 0U;
		for (unsigned i = 1U; i <= didEnd; ++i) dsum += x[i];
		assert((dsum & 0xFFU) == 0U);
	}
	printf("[PASS] 240Hz EDID 1.4 + DisplayID 2.0 (portrait & landscape checksums)\n");
}

static void test_edid_185hz_masked(void)
{
	const uint8_t uuid[16] = { 1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16 };
	const uint32_t mask185 = BALDUR_PANEL_MODE_ALL_MASK & ~1U; /* hide 240Hz */
	uint8_t edid[256] = { 0 };
	assert(baldur_panel_build_edid(edid, 1440U, 2304U, 113U, 181U, uuid, mask185, 185U));
	for (unsigned blk = 0U; blk < 2U; ++blk) {
		unsigned sum = 0U;
		for (unsigned i = 0U; i < 128U; ++i) sum += edid[blk * 128U + i];
		assert((sum & 0xFFU) == 0U);
	}
	const uint8_t *x = edid + 128;
	const unsigned didEnd = 5U + (unsigned)x[2];
	assert(didEnd == 107U && didEnd < 127U);
	unsigned dsum = 0U;
	for (unsigned i = 1U; i <= didEnd; ++i) dsum += x[i];
	assert((dsum & 0xFFU) == 0U);
	/* First Type VII block header is at x + 5 + 19 = x + 24; 4 entries (185/165/120/90 Hz). */
	const uint8_t *blk7 = x + 24;
	assert(blk7[0] == 0x22U && blk7[2] == 80U);
	const uint8_t *t0 = blk7 + 3;
	const uint32_t khz0 = ((uint32_t)t0[0] | ((uint32_t)t0[1] << 8) | ((uint32_t)t0[2] << 16)) + 1U;
	const uint64_t expected185Khz = ((uint64_t)(1440U + BALDUR_PANEL_RB_HBLANK) *
	                                 (uint64_t)(2304U + BALDUR_PANEL_RB_VBLANK) * 185ULL + 500ULL) / 1000ULL;
	assert(khz0 == (uint32_t)expected185Khz);
	assert(t0[3] == 0x88U); /* 185Hz marked preferred */
	assert(blk7[3 + 20 + 3] == 0x08U);
	assert(blk7[3 + 40 + 3] == 0x08U);
	assert(blk7[3 + 60 + 3] == 0x08U);
	printf("[PASS] 185Hz-capped EDID 1.4 + DisplayID 2.0 (185/165/120/90Hz, 185Hz preferred)\n");
}

int main(void)
{
	test_timing_tables();
	test_dsi_and_backlight();
	test_smmu_and_vig();
	test_vsync_irq();
	test_edid_240hz();
	test_edid_185hz_masked();
	printf("ALL HES-W00 DPU 240Hz HOST TESTS PASSED\n");
	return 0;
}
