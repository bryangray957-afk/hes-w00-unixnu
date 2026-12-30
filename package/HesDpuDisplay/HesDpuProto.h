/* SPDX-License-Identifier: BSD-2-Clause-Patent */
/*
 * Honor WIN Tablet (HES-W00 / HNHES-Q, SM8850P / CanoeP v2)
 * DPU v13.0 Command-Mode OLED (1440x2304 @ 60/90/120/165/185/240 Hz),
 * Apps SMMU v500, DSI v2.10 TPG Command FIFO, and 14-bit DCS Backlight
 * pure freestanding C11 definitions and protocol helpers.
 */
#ifndef HES_DPU_PROTO_H
#define HES_DPU_PROTO_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ---- SM8850P MDSS / DPU v13.0 offsets relative to MDSS (0x09800000) ---- */
#define HES_DPU_MDSS_PA                 0x09800000ULL
#define HES_DPU_MDSS_SIZE               0x001C9000ULL

#define HES_DPU_VIG0_REC0               0x0002D000U
#define HES_DPU_VIG1_REC0               0x00036000U
#define HES_DPU_REC_SIZE                0x0014U /* SRC_SIZE: (height << 16) | pipe_width */
#define HES_DPU_REC_XY                  0x0018U /* SRC_XY:   (y << 16) | x */
#define HES_DPU_REC_ADDR                0x004CU /* SRC0_ADDR */
#define HES_DPU_REC_STRIDE              0x005CU /* SRC_YSTRIDE0 */

#define HES_DPU_CTL_BASE                0x00020000U
#define HES_DPU_CTL_STEP                0x00001000U
#define HES_DPU_CTL_COUNT               6U
#define HES_DPU_CTL_LAYER0              0x0000U
#define HES_DPU_CTL_LAYER1              0x0004U
#define HES_DPU_CTL_TOP                 0x0014U
#define HES_DPU_CTL_FLUSH               0x0018U
#define HES_DPU_CTL_START               0x001CU
#define HES_DPU_CTL_INTF_ACTIVE         0x00F4U
#define HES_DPU_CTL_FETCH_ACTIVE        0x00FCU

#define HES_DPU_FLUSH_VIG01             ((1U << 0) | (1U << 1))
#define HES_DPU_FLUSH_CTL               (1U << 17)
#define HES_DPU_FLUSH_VIG01_CTL         (HES_DPU_FLUSH_VIG01 | HES_DPU_FLUSH_CTL)
#define HES_DPU_FETCH_VIG01_MASK        ((1U << 16) | (1U << 17))

/* INTF0..INTF3 relative to MDSS */
#define HES_DPU_INTF_BASE               0x0018E000U
#define HES_DPU_INTF_STEP               0x00001000U
#define HES_DPU_INTF_COUNT              4U
#define HES_DPU_INTF1_BASE              (HES_DPU_INTF_BASE + HES_DPU_INTF_STEP) /* 0x18F000 */
#define HES_DPU_INTF_FRAMES             0x00ACU
#define HES_DPU_INTF_LINES              0x00B0U
#define HES_DPU_INTF_INTR_EN_OFF        0x01C0U
#define HES_DPU_INTF_INTR_ST_OFF        0x01C4U
#define HES_DPU_INTF_INTR_CLR_OFF       0x01C8U

/* Command-mode TE registers on INTF_i */
#define HES_DPU_TEAR_EN                 0x0284U
#define HES_DPU_TEAR_VSYNC              0x0288U
#define HES_DPU_TEAR_SYNC_HEIGHT        0x028CU
#define HES_DPU_TEAR_INIT               0x0294U
#define HES_DPU_TEAR_RDPTR              0x0298U
#define HES_DPU_TEAR_RD_PTR_IRQ_CFG     0x02A4U
#define HES_DPU_TEAR_WR_PTR_IRQ_CFG     0x02A8U
#define HES_DPU_TEAR_AUTOREF            0x02B4U

/* GICv3 SPI 83 / INTID 115 (level-high shared MDSS interrupt) */
#define HES_DPU_MDSS_SPI                83U
#define HES_DPU_MDSS_INTID              (HES_DPU_MDSS_SPI + 32U) /* 115 */
#define HES_DPU_MDSS_HW_INTR_STATUS     0x000010U
#define HES_DPU_MDSS_HW_INTR_MDP        (1U << 0)
#define HES_DPU_MDSS_HW_INTR_DSI0       (1U << 4)
#define HES_DPU_MDSS_HW_INTR_DSI1       (1U << 5)

#define HES_DPU_MDP_INTR2_EN            0x001008U
#define HES_DPU_MDP_INTR2_STATUS        0x00100CU
#define HES_DPU_MDP_INTR2_CLEAR         0x00102CU
#define HES_DPU_MDP_INTR_EN             0x001010U
#define HES_DPU_MDP_INTR_STATUS         0x001014U
#define HES_DPU_MDP_INTR_CLEAR          0x001018U
#define HES_DPU_MDP_HIST_INTR_EN        0x00101CU
#define HES_DPU_MDP_HIST_INTR_STATUS    0x001020U
#define HES_DPU_MDP_HIST_INTR_CLEAR     0x001024U

#define HES_DPU_INTF1_TEAR_INTR_EN      0x0018F800U
#define HES_DPU_INTF1_TEAR_INTR_ST      0x0018F804U
#define HES_DPU_INTF1_TEAR_INTR_CLR     0x0018F808U
#define HES_DPU_INTF2_TEAR_INTR_EN      0x00190800U
#define HES_DPU_INTF2_TEAR_INTR_ST      0x00190804U
#define HES_DPU_INTF2_TEAR_INTR_CLR     0x00190808U

#define HES_DPU_TEAR_IRQ_AR_DONE        (1U << 0)
#define HES_DPU_TEAR_IRQ_WR_PTR         (1U << 1)
#define HES_DPU_TEAR_IRQ_RD_PTR         (1U << 2)
#define HES_DPU_TEAR_IRQ_TE_ASSERT      (1U << 3)
#define HES_DPU_TEAR_IRQ_TEAR_DETECT    (1U << 4)
#define HES_DPU_TEAR_IRQ_TE_DEASSERT    (1U << 6)

#define HES_DPU_VSYNC_MODE_OFF          0U
#define HES_DPU_VSYNC_MODE_RD_PTR       1U
#define HES_DPU_VSYNC_MODE_AR_DONE      2U
#define HES_DPU_VSYNC_MODE_TE_ASSERT    3U
#define HES_DPU_VSYNC_MODE_WR_PTR       4U
#define HES_DPU_VSYNC_IRQ_STORM_LIMIT   64U

/* ---- SM8850P DSI v2.10 controllers (6G +4 shift included) ---- */
#define HES_DPU_DSI0_PA                 0x09AC0000ULL
#define HES_DPU_DSI1_PA                 0x09AC3000ULL
#define HES_DPU_DSI_SIZE                0x00001000ULL
#define HES_DSI_CTRL_OFF                0x0004U
#define HES_DSI_STATUS_OFF              0x0008U
#define HES_DSI_CMD_MODE_DMA_CTRL_OFF   0x003CU
#define HES_DSI_DMA_CMD_LENGTH_OFF      0x004CU
#define HES_DSI_TRIG_CTRL_OFF           0x0084U
#define HES_DSI_TRIG_DMA_OFF            0x0090U
#define HES_DSI_ERR_INT_MASK0_OFF       0x010CU
#define HES_DSI_INT_CTRL_OFF            0x0110U
#define HES_DSI_INT_CTRL_W1C_MASK       0x51115501U
#define HES_DSI_TPG_DMA_FIFO_CTRL_OFF   0x015CU
#define HES_DSI_TPG_DMA_FIFO_DATA_OFF   0x017CU
#define HES_DSI_CMD_CFG_OFF             0x0390U

#define HES_DSI_CTRL_ENABLE             (1U << 0)
#define HES_DSI_CTRL_CMD_EN             (1U << 2)
#define HES_DSI_STATUS_DMA_BUSY         (1U << 0)
#define HES_DSI_STATUS_CMD_MDP_BUSY     (1U << 2)
#define HES_DSI_DMA_LOW_POWER           (1U << 26)
#define HES_DSI_DMA_EMBEDDED            (1U << 28)
#define HES_DSI_DMA_BROADCAST           (1U << 31)
#define HES_DSI_TRIG_DMA_MASK           0x7U
#define HES_DSI_TRIG_DMA_SW             0x4U
#define HES_DSI_INTR_CMD_DMA_DONE       (1U << 0)
#define HES_DSI_INTR_ENABLE_MASK        0x02220202U
#define HES_DSI_TPG_FIFO_CMD_MODE       0x00030006U

/* ---- Apps SMMU v500 (0x15000000) — NEVER write CB_TLBIALL (0x618)! ---- */
#define HES_DPU_SMMU_PA                 0x15000000ULL
#define HES_DPU_SMMU_SIZE               0x00200000ULL
#define HES_DPU_SMMU_SID                0x0800U
#define HES_DPU_SMMU_SID_ALT            0x1000U
#define HES_DPU_SMMU_FSR_FAULT          (0x000001FEU | (1U << 30) | (1U << 31))
#define HES_DPU_SMMU_CBA2R_VA64         1U
#define HES_DPU_SMMU_CBAR_S1_BYP        ((1U << 16) | (0xFU << 12) | (3U << 8))
#define HES_DPU_SMMU_SCTLR_ON           ((1U << 12) | (1U << 5) | (1U << 2) | (1U << 1) | (1U << 0))
#define HES_DPU_SMMU_TCR_64GB           ((1U << 23) | (3U << 12) | (1U << 10) | (1U << 8) | 28U)
#define HES_DPU_SMMU_TCR2_40BIT         (2U | (7U << 15))
#define HES_DPU_SMMU_MAIR0              (0x44U | (0xFFU << 8) | (0x04U << 16) | (0xF4U << 24))
#define HES_DPU_SMMU_ASID               0U
#define HES_DPU_SMMU_CB_TLBIASID        0x0610U
#define HES_DPU_SMMU_CB_TLBSYNC         0x07F0U
#define HES_DPU_SMMU_CB_TLBSTATUS       0x07F4U

/* IOVA layout (66 contiguous 4 KiB pages):
 *   Page 0     : L1 table:
 *                  L1[1] -> Page 1 L2 table (0x40000000..0x47FFFFFF, 4 x 32 MiB 4K slots)
 *                  L1[2] -> 1 GiB identity block (0x80000000..0xBFFFFFFF)
 *                  L1[3] -> 1 GiB identity block (0xC0000000..0xFFFFFFFF, splash 0xFC800000)
 *   Page 1     : L2 table (L2[0..63] -> Pages 2..65)
 *   Pages 2..65: 64 L3 tables (4 slots x 16 L3 tables/slot) */
#define HES_DPU_SLOT_BASE               0x40000000U
#define HES_DPU_SLOT_BYTES              (32U << 20)
#define HES_DPU_SLOTS                   4U
#define HES_DPU_SLOT_PAGES              (HES_DPU_SLOT_BYTES / 0x1000U)
#define HES_DPU_SLOT_L3_PER_SLOT        (HES_DPU_SLOT_BYTES >> 21)
#define HES_DPU_PT_L3_FIRST_PAGE        2U
#define HES_DPU_PT_TOTAL_PAGES          (HES_DPU_PT_L3_FIRST_PAGE + HES_DPU_SLOTS * HES_DPU_SLOT_L3_PER_SLOT) /* 66 */

/* ---- HES-W00 Panel Geometry & 14-bit DCS Backlight (qcom,mdss_dsi_260_494_8p4_dphy_cmd_ver_002) ---- */
#define HES_PANEL_WIDTH                 1440U
#define HES_PANEL_HEIGHT                2304U
#define HES_PANEL_STRIDE                5760U
#define HES_SPLASH_FB_PA                0xFC800000U

#define HES_BL_DBV_MIN                  0x0008U
#define HES_BL_DBV_MAX                  0x3FFFU
#define HES_BL_DBV_DEFAULT              0x1600U
#define HES_BL_NITS_MIN                 2U
#define HES_BL_NITS_MID                 140U
#define HES_BL_NITS_MAX                 460U

struct hes_dpu_vig_regs {
	uint32_t addr;
	uint32_t stride;
	uint32_t size;
	uint32_t xy;
};

struct hes_dpu_ctl_regs {
	uint32_t layer0;
	uint32_t layer1;
	uint32_t top;
	uint32_t flush;
	uint32_t intf_active;
	uint32_t fetch_active;
};

struct hes_dcs_short_cmd {
	uint8_t reg;
	uint8_t val;
};

struct hes_panel_timing_cmds {
	uint32_t hz;
	uint8_t  timing_idx;
	uint8_t  count;
	const struct hes_dcs_short_cmd *cmds;
};

enum hes_dpu_vsync_isr_action {
	HES_DPU_VSYNC_ACT_NONE     = 0,
	HES_DPU_VSYNC_ACT_VBLANK   = 1,
	HES_DPU_VSYNC_ACT_SPURIOUS = 2,
	HES_DPU_VSYNC_ACT_STORM    = 3,
};

struct hes_dpu_vsync_stats {
	uint32_t mode;
	uint32_t target_mask;
	uint32_t storm_limit;
	uint32_t spurious_streak;
	uint32_t spurious_total;
	uint32_t storm_tripped;
	uint32_t dt_samples;
	uint32_t dt_last_us;
	uint32_t dt_min_us;
	uint32_t dt_max_us;
	uint64_t count;
	uint64_t last_abs;
	uint64_t last_cont;
	uint32_t last_frame;
	uint32_t last_rdptr;
	uint32_t last_raw_st;
};

struct hes_dpu_vsync_snap {
	uint64_t abs_time;
	uint64_t cont_time;
	uint64_t count;
	uint32_t frame;
	uint32_t rdptr;
	uint32_t dt_last_us;
	uint32_t dt_min_us;
	uint32_t dt_max_us;
	uint32_t spurious;
	uint32_t storm_tripped;
};

/* SMMU / DPU helpers */
uint64_t hes_dpu_smmu_leaf(uint64_t pa);
uint64_t hes_dpu_smmu_l1_block(uint64_t pa_1g);
bool     hes_dpu_validate_vig_pair(uint32_t width, uint32_t height, uint32_t stride,
                                   uint32_t panel_pa, const struct hes_dpu_vig_regs vig[2]);
int      hes_dpu_pick_active_ctl(const struct hes_dpu_ctl_regs ctls[HES_DPU_CTL_COUNT]);
uint32_t hes_dpu_find_smr_bank(const uint32_t *smrs, const uint32_t *s2crs,
                               uint32_t nsmr, uint32_t ncb, uint16_t sid,
                               uint32_t *out_smr_idx, uint32_t *out_s2cr);
uint32_t hes_dpu_pick_free_bank(const uint32_t *smrs, const uint32_t *s2crs,
                                uint32_t nsmr, const uint32_t *cb_sctlr, uint32_t ncb);
uint32_t hes_dpu_pt_total_pages(void);
bool     hes_dpu_pt_init_tables(uint64_t *pt_va, uint64_t pt_pa, uint32_t panel_pa);
uint32_t hes_dpu_pt_map_slot(uint64_t *pt_va, unsigned slot, const uint64_t *pages, unsigned count);

/* VBlank IRQ helpers */
uint32_t hes_dpu_vsync_mode_mask(uint32_t mode);
uint32_t hes_dpu_vsync_rdptr_cfg_sanitize_v2(uint32_t cur_cfg, uint32_t tear_init,
                                             uint32_t sync_height, uint32_t panel_height);
void     hes_dpu_vsync_stats_init(struct hes_dpu_vsync_stats *s, uint32_t mode, uint32_t storm_limit);
void     hes_dpu_vsync_stats_on_wake(struct hes_dpu_vsync_stats *s);
enum hes_dpu_vsync_isr_action hes_dpu_vsync_stats_step(struct hes_dpu_vsync_stats *s,
                                                       uint32_t raw_st, uint64_t abs_now,
                                                       uint64_t cont_now, uint64_t ticks_per_sec,
                                                       uint32_t frame, uint32_t rdptr);
void     hes_dpu_vsync_stats_to_snap(const struct hes_dpu_vsync_stats *s,
                                     struct hes_dpu_vsync_snap *out);

/* DSI v2.10 packet builders & HES-W00 panel timing tables */
uint32_t hes_dsi_pack_dcs_short(uint8_t vc, uint8_t reg, uint8_t val, bool last);
uint32_t hes_dsi_cmd_dma_ctrl_val(uint32_t saved, bool lp_mode);
size_t   hes_dsi_build_dcs_bl_14bit(uint16_t level_14bit, uint8_t out_pkt[8]);
const struct hes_panel_timing_cmds *hes_panel_timing_for_hz(uint32_t hz);
bool     hes_panel_hz_supported(uint32_t hz);

/* 14-bit inverted DBV backlight curves (2..460 nits, 0x0008..0x3FFF) */
uint16_t hes_bl_nits_to_dbv(int32_t fixed_nits_16_16, uint32_t max_nits);
uint16_t hes_bl_millinits_to_dbv(int32_t milli_nits, uint32_t max_nits);
uint16_t hes_bl_slider_to_dbv(int32_t fixed_frac_16_16, uint32_t max_nits);

#ifdef __cplusplus
}
#endif

#endif /* HES_DPU_PROTO_H */
