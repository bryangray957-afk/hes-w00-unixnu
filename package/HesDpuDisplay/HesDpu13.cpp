// SPDX-License-Identifier: BSD-2-Clause-Patent
/*
 * Honor WIN Tablet (HES-W00 / HNHES-Q, SM8850P / CanoeP v2)
 * Native DPU v13.0 Command-Mode OLED (1440x2304 @ 60/90/120/165/185/240 Hz)
 * Zero-Copy Scanout, INTF1_TEAR_INTR VBlank IRQ (GICv3 SPI 83 / INTID 115),
 * and DSI v2.10 Internal TPG Command FIFO Driver (DCS timing switch + 14-bit BL).
 */
#include <IOKit/IOBufferMemoryDescriptor.h>
#include <IOKit/IODeviceMemory.h>
#include <IOKit/IOLib.h>
#include <IOKit/IOLocks.h>
#include <kern/clock.h>
#include <kern/task.h>
#include <pexpert/pexpert.h>
#include <stdint.h>
#include <string.h>

#include "HesDpuProto.h"
#include "../BaldurDpuDisplay/BaldurDpuDisplay.h"

extern "C" {
IOReturn armcpu_spi_attach(uint32_t intid, bool edge, void (*handler)(void *), void *context,
                           uint32_t *readback, uint64_t *router) __attribute__((weak_import));
IOReturn armcpu_spi_mask(uint32_t intid, bool masked) __attribute__((weak_import));
uint64_t mach_continuous_time(void);
void     baldur_a840_kick_display(void) __attribute__((weak_import));
void     baldur_gop_panel_rate_changed(uint32_t hz, uint32_t gen, int status) __attribute__((weak_import));

/* Internal DSI0 FIFO API shared with HesDcsBacklight.cpp */
bool hes_dsi0_is_cmd_mode_active(uint32_t *ctrl_out, uint32_t *st_out);
bool hes_dsi0_send_dcs_short(uint8_t reg, uint8_t val);
bool hes_dsi0_send_dcs_bl_14bit(uint16_t level_14bit, uint32_t *ctrl_out, uint32_t *st_out);
bool hes_dsi0_send_dcs_bl_14bit_ex(uint16_t level_14bit, uint32_t *ctrl_out, uint32_t *st_out,
                                   bool *triggered_out);

volatile uint32_t native_ufs_dpu_state = 0U;
}

namespace {

struct MapWin {
	IOMemoryMap *map = nullptr;
	uintptr_t va = 0;
};

bool mapMmio(MapWin &w, uint64_t pa, uint64_t sz)
{
	IODeviceMemory *m = IODeviceMemory::withRange(pa, sz);
	w.map = m ? m->map(kIOMapAnywhere | kIOMapInhibitCache) : nullptr;
	if (m) m->release();
	w.va = w.map ? static_cast<uintptr_t>(w.map->getVirtualAddress()) : 0;
	return w.va != 0;
}

void unmapMmio(MapWin &w)
{
	if (w.map) {
		w.map->release();
		w.map = nullptr;
	}
	w.va = 0;
}

inline uint32_t rd(uintptr_t b, uint32_t o)
{
	uint32_t v = *reinterpret_cast<volatile uint32_t *>(b + o);
	__asm__ volatile("dsb ld" ::: "memory");
	return v;
}

inline void wr(uintptr_t b, uint32_t o, uint32_t v)
{
	*reinterpret_cast<volatile uint32_t *>(b + o) = v;
	__asm__ volatile("dsb sy" ::: "memory");
}

void cleanRange(uintptr_t va, size_t size)
{
	for (uintptr_t l = va & ~63ULL; l < va + size; l += 64U) {
		__asm__ volatile("dc civac, %0" :: "r"(l) : "memory");
	}
	__asm__ volatile("dsb sy" ::: "memory");
}

/* ---- Global DPU / SMMU / DFPS State ---- */
struct HesDpuState {
	MapWin mdss, smmu, dsi0;
	uintptr_t cbVa = 0;
	IOBufferMemoryDescriptor *ptBuf = nullptr;
	uintptr_t ptVa = 0;
	uint64_t  ptPa = 0;
	uint32_t  panel = HES_SPLASH_FB_PA;
	uint32_t  stride = HES_PANEL_STRIDE;
	uint32_t  width = HES_PANEL_WIDTH;
	uint32_t  height = HES_PANEL_HEIGHT;
	uint32_t  oldBank = 0U;
	uint32_t  newBank = 0U;
	uint32_t  smrIdx = 0U;
	uint32_t  oldS2cr = 0U;
	int       ctlIdx = -1;
	uint32_t  ctlOff = HES_DPU_CTL_BASE;
	uint32_t  flushMask = HES_DPU_FLUSH_VIG01;
	bool      needCtlStart = false;
	int       intfIdx = -1;
	uint32_t  intfOff = HES_DPU_INTF1_BASE;
	bool      live = false;
	bool      tried = false;
	bool      dfpsReady = false;
	uint32_t  flipSync = 0U;
	uint32_t  faults = 0U;
	uint32_t  flips = 0U;
	uint32_t  epoch = 1U;
	uint32_t  hwHzBefore = 0U;
	uint32_t  hwHzAfter = 0U;
	uint32_t  liveHz = 120U;
	uint32_t  dfpsGen = 0U;
	uint32_t  dfpsRollbacks = 0U;
	uint32_t  autorefReg = 0U;
	int       standbyMode = 0;
	volatile uint32_t sleeping = 0U;
	volatile uint32_t dsiLock = 0U;
	volatile uint32_t dfpsLock = 0U;
	char      status[256] = "not-started";
	char      census[256] = "";
} gDpu;

struct HesVsyncIrqState {
	void (*cb)(void *) = nullptr;
	void *ctx = nullptr;
	void (*paceCb)(void) = nullptr;
	uint64_t ticksPerSec = 19200000ULL;
	uint32_t mode = HES_DPU_VSYNC_MODE_OFF;
	uint32_t targetMask = 0U;
	uint32_t attachRb = 0U;
	uint64_t attachRouter = 0ULL;
	uint32_t spiAttached = 0U;
	uint32_t enabled = 0U;
	uint32_t sleeping = 0U;
	uint32_t isrActive = 0U;
	uint32_t seq = 0U;
	struct hes_dpu_vsync_stats stats = {};
} gVsyncIrq;

static const uint32_t kVigRec0[2] = { HES_DPU_VIG0_REC0, HES_DPU_VIG1_REC0 };

static inline void dsiLockAcquire(void)
{
	while (__atomic_exchange_n(&gDpu.dsiLock, 1U, __ATOMIC_ACQUIRE) != 0U) {
		__asm__ volatile("yield" ::: "memory");
	}
}

static inline void dsiLockRelease(void)
{
	__atomic_store_n(&gDpu.dsiLock, 0U, __ATOMIC_RELEASE);
}

static inline void dfpsLockAcquire(void)
{
	while (__atomic_exchange_n(&gDpu.dfpsLock, 1U, __ATOMIC_ACQUIRE) != 0U) {
		__asm__ volatile("yield" ::: "memory");
	}
}

static inline void dfpsLockRelease(void)
{
	__atomic_store_n(&gDpu.dfpsLock, 0U, __ATOMIC_RELEASE);
}

static uintptr_t ensureDsi0Locked(void)
{
	if (!gDpu.dsi0.va) {
		(void)mapMmio(gDpu.dsi0, HES_DPU_DSI0_PA, HES_DPU_DSI_SIZE);
	}
	return gDpu.dsi0.va;
}

static bool dsiLpModeEnabled(void)
{
	static int cached = -1;
	if (cached < 0) {
		unsigned hs = 0U;
		(void)PE_parse_boot_argn("dsi-cmd-hs", &hs, sizeof(hs));
		cached = (hs != 0U) ? 0 : 1;
	}
	return cached != 0;
}

/* Transmit a single FIFO command on DSI0 (caller holds dsiLock).
 * SM8850P DSI v2.10 FIFO quirk: 4-byte short packets require TWO 32-bit
 * words written to TPG_DMA_FIFO_DATA while keeping DMA_CMD_LENGTH = 4.
 * triggeredOut separates a packet that never left (false) from one that failed
 * after the trigger, whose effect on the panel is unknown (true). */
static bool dsi0SendFifoLocked(uint32_t w0, uint32_t w1, uint32_t byteLen,
                               uint32_t *ctrlOut, uint32_t *stOut, bool *triggeredOut = nullptr)
{
	if (triggeredOut) *triggeredOut = false;
	uintptr_t b = ensureDsi0Locked();
	if (!b) {
		if (ctrlOut) *ctrlOut = 0U;
		if (stOut)   *stOut   = 0U;
		return false;
	}
	const uint32_t ctrl = rd(b, HES_DSI_CTRL_OFF);
	uint32_t st = rd(b, HES_DSI_STATUS_OFF);
	if (ctrlOut) *ctrlOut = ctrl;
	if ((ctrl & (HES_DSI_CTRL_ENABLE | HES_DSI_CTRL_CMD_EN)) !=
	    (HES_DSI_CTRL_ENABLE | HES_DSI_CTRL_CMD_EN)) {
		if (stOut) *stOut = st;
		return false;
	}

	/* 1. Wait for CMD_MODE_MDP_BUSY (bit 2) and DMA_BUSY (bit 0) idle (<= 15 ms) */
	bool idle = false;
	for (unsigned i = 0U; i < 1500U; ++i) {
		st = rd(b, HES_DSI_STATUS_OFF);
		if ((st & (HES_DSI_STATUS_DMA_BUSY | HES_DSI_STATUS_CMD_MDP_BUSY)) == 0U) {
			idle = true;
			break;
		}
		IODelay(10);
	}
	if (!idle) {
		if (stOut) *stOut = st;
		return false;
	}

	/* 2. Select SW DMA trigger & clear pending CMD_MODE_DMA_DONE (bit 0) */
	const uint32_t trig = rd(b, HES_DSI_TRIG_CTRL_OFF);
	if ((trig & HES_DSI_TRIG_DMA_MASK) != HES_DSI_TRIG_DMA_SW) {
		wr(b, HES_DSI_TRIG_CTRL_OFF, (trig & ~HES_DSI_TRIG_DMA_MASK) | HES_DSI_TRIG_DMA_SW);
	}
	const uint32_t ic = rd(b, HES_DSI_INT_CTRL_OFF);
	wr(b, HES_DSI_INT_CTRL_OFF, (ic & HES_DSI_INTR_ENABLE_MASK) | HES_DSI_INTR_CMD_DMA_DONE);

	/* 3. Flush TPG FIFO and push two 32-bit words */
	wr(b, HES_DSI_TPG_DMA_FIFO_CTRL_OFF, HES_DSI_TPG_FIFO_CMD_MODE);
	wr(b, HES_DSI_TPG_DMA_FIFO_DATA_OFF, w0);
	wr(b, HES_DSI_TPG_DMA_FIFO_DATA_OFF, w1);

	/* 4. Configure embedded FIFO packet + LP/HS bit in CMD_MODE_DMA_CTRL */
	const uint32_t dmacSaved = rd(b, HES_DSI_CMD_MODE_DMA_CTRL_OFF);
	const uint32_t dmacVal = hes_dsi_cmd_dma_ctrl_val(dmacSaved, dsiLpModeEnabled());
	wr(b, HES_DSI_CMD_MODE_DMA_CTRL_OFF, dmacVal);

	const uint32_t cfgSaved = rd(b, HES_DSI_CMD_CFG_OFF);
	wr(b, HES_DSI_CMD_CFG_OFF, cfgSaved & ~2U);

	/* 5. Commit byte length (4 for short, 8 for long) and trigger SW DMA */
	wr(b, HES_DSI_DMA_CMD_LENGTH_OFF, byteLen);
	wr(b, HES_DSI_TRIG_DMA_OFF, 1U);
	if (triggeredOut) *triggeredOut = true;

	/* 6. Poll CMD_MODE_DMA_DONE (bit 0) up to 10 ms */
	bool ok = false;
	for (unsigned i = 0U; i < 1000U; ++i) {
		const uint32_t is = rd(b, HES_DSI_INT_CTRL_OFF);
		if ((is & HES_DSI_INTR_CMD_DMA_DONE) != 0U) {
			wr(b, HES_DSI_INT_CTRL_OFF, (is & HES_DSI_INTR_ENABLE_MASK) | HES_DSI_INTR_CMD_DMA_DONE);
			ok = true;
			break;
		}
		IODelay(10);
	}

	/* Restore CMD_CFG and CMD_MODE_DMA_CTRL */
	wr(b, HES_DSI_CMD_CFG_OFF, cfgSaved);
	wr(b, HES_DSI_CMD_MODE_DMA_CTRL_OFF, dmacSaved);
	st = rd(b, HES_DSI_STATUS_OFF);
	if (stOut) *stOut = st;
	return ok;
}

static bool sendTimingSequence(uint32_t targetHz, unsigned *sentOut)
{
	const struct hes_panel_timing_cmds *tbl = hes_panel_timing_for_hz(targetHz);
	if (!tbl) {
		if (sentOut) *sentOut = 0U;
		return false;
	}
	dsiLockAcquire();
	bool ok = true;
	unsigned sent = 0U;
	for (unsigned i = 0U; i < tbl->count; ++i) {
		const uint32_t pkt = hes_dsi_pack_dcs_short(0U, tbl->cmds[i].reg, tbl->cmds[i].val, true);
		if (!dsi0SendFifoLocked(pkt, 0U, 4U, nullptr, nullptr)) {
			ok = false;
			break;
		}
		sent++;
		IODelay(50);
	}
	dsiLockRelease();
	if (sentOut) *sentOut = sent;
	return ok;
}

static uint32_t measureIntfHz(uint32_t windowMs)
{
	if (!gDpu.mdss.va || gDpu.intfIdx < 0 || windowMs == 0U) {
		return 0U;
	}
	const uint32_t f0 = rd(gDpu.mdss.va, gDpu.intfOff + HES_DPU_INTF_FRAMES);
	IOSleep(windowMs);
	const uint32_t f1 = rd(gDpu.mdss.va, gDpu.intfOff + HES_DPU_INTF_FRAMES);
	if (f1 < f0) {
		return 0U;
	}
	return ((f1 - f0) * 1000U + windowMs / 2U) / windowMs;
}

/* SM8850P QSMMU-v500: strictly CB_TLBIASID (0x610) + CB_TLBSYNC (0x7F0)=1.
 * NEVER write CB_TLBIALL (0x618)! */
static void tlbInvalidate(uintptr_t cbVa)
{
	if (!cbVa) return;
	wr(cbVa, HES_DPU_SMMU_CB_TLBIASID, HES_DPU_SMMU_ASID);
	wr(cbVa, HES_DPU_SMMU_CB_TLBSYNC, 1U);
	for (int i = 0; i < 1000 && (rd(cbVa, HES_DPU_SMMU_CB_TLBSTATUS) & 1U); ++i) {
		IODelay(10);
	}
}

static void writePipesAndFlush(uint32_t iova, uint32_t stride)
{
	for (unsigned p = 0U; p < 2U; ++p) {
		const uint32_t r = kVigRec0[p];
		wr(gDpu.mdss.va, r + HES_DPU_REC_ADDR, iova);
		const uint32_t curStr = rd(gDpu.mdss.va, r + HES_DPU_REC_STRIDE);
		if ((curStr & 0xFFFFU) != (stride & 0xFFFFU)) {
			wr(gDpu.mdss.va, r + HES_DPU_REC_STRIDE, (curStr & ~0xFFFFU) | (stride & 0xFFFFU));
		}
	}
	wr(gDpu.mdss.va, gDpu.ctlOff + HES_DPU_CTL_FLUSH, gDpu.flushMask);
	if (gDpu.needCtlStart) {
		wr(gDpu.mdss.va, gDpu.ctlOff + HES_DPU_CTL_START, 1U);
	}
}

static bool waitFlushClear(uint32_t mask, int maxLoops500Us)
{
	for (int i = 0; i < maxLoops500Us; ++i) {
		if ((rd(gDpu.mdss.va, gDpu.ctlOff + HES_DPU_CTL_FLUSH) & mask) == 0U) {
			return true;
		}
		IODelay(500);
	}
	return (rd(gDpu.mdss.va, gDpu.ctlOff + HES_DPU_CTL_FLUSH) & mask) == 0U;
}

static void bankBack(void)
{
	if (gDpu.smmu.va) {
		wr(gDpu.smmu.va, 0xC00U + 4U * gDpu.smrIdx, gDpu.oldS2cr);
	}
	if (gDpu.cbVa) {
		wr(gDpu.cbVa, 0x00U, 0U);
		tlbInvalidate(gDpu.cbVa);
		wr(gDpu.cbVa, 0x58U, rd(gDpu.cbVa, 0x58U));
	}
}

static bool probeFlushMode(uint32_t *lastFlushOut)
{
	wr(gDpu.mdss.va, gDpu.ctlOff + HES_DPU_CTL_FLUSH, HES_DPU_FLUSH_VIG01);
	if (waitFlushClear(HES_DPU_FLUSH_VIG01, 50)) {
		gDpu.flushMask = HES_DPU_FLUSH_VIG01;
		gDpu.needCtlStart = false;
		if (lastFlushOut) *lastFlushOut = rd(gDpu.mdss.va, gDpu.ctlOff + HES_DPU_CTL_FLUSH);
		return true;
	}
	wr(gDpu.mdss.va, gDpu.ctlOff + HES_DPU_CTL_FLUSH, HES_DPU_FLUSH_VIG01_CTL);
	if (waitFlushClear(HES_DPU_FLUSH_VIG01, 50)) {
		gDpu.flushMask = HES_DPU_FLUSH_VIG01_CTL;
		gDpu.needCtlStart = false;
		if (lastFlushOut) *lastFlushOut = rd(gDpu.mdss.va, gDpu.ctlOff + HES_DPU_CTL_FLUSH);
		return true;
	}
	wr(gDpu.mdss.va, gDpu.ctlOff + HES_DPU_CTL_START, 1U);
	if (waitFlushClear(HES_DPU_FLUSH_VIG01, 50)) {
		gDpu.flushMask = HES_DPU_FLUSH_VIG01;
		gDpu.needCtlStart = true;
		if (lastFlushOut) *lastFlushOut = rd(gDpu.mdss.va, gDpu.ctlOff + HES_DPU_CTL_FLUSH);
		return true;
	}
	if (lastFlushOut) *lastFlushOut = rd(gDpu.mdss.va, gDpu.ctlOff + HES_DPU_CTL_FLUSH);
	return false;
}

static int applyPanelHzInternal(uint32_t targetHz, bool notifyGop)
{
	if (!hes_panel_hz_supported(targetHz)) {
		return -1;
	}
	if (!gDpu.mdss.va || gDpu.intfIdx < 0) {
		return -2;
	}
	dfpsLockAcquire();
	unsigned sent = 0U;
	const bool txOk = sendTimingSequence(targetHz, &sent);
	if (!txOk) {
		dfpsLockRelease();
		printf("HES DPU: DCS switch %uHz failed after %u cmds (lp=%u)\n",
		       targetHz, sent, dsiLpModeEnabled() ? 1U : 0U);
		return -3;
	}
	const uint32_t measured = measureIntfHz(200U);
	if (measured == 0U) {
		/* Panel stopped ticking TE/frames: roll back immediately to 120 Hz. */
		unsigned rbSent = 0U;
		(void)sendTimingSequence(120U, &rbSent);
		const uint32_t rbHz = measureIntfHz(150U);
		gDpu.dfpsRollbacks++;
		gDpu.liveHz = (rbHz > 0U) ? 120U : gDpu.liveHz;
		gDpu.dfpsGen++;
		dfpsLockRelease();
		printf("HES DPU: %uHz produced 0 frames, rolled back to 120Hz (rbSent=%u rbMeas=%uHz)\n",
		       targetHz, rbSent, rbHz);
		if (notifyGop && baldur_gop_panel_rate_changed) {
			baldur_gop_panel_rate_changed(gDpu.liveHz, gDpu.dfpsGen, -4);
		}
		return -4;
	}
	gDpu.hwHzAfter = measured;
	gDpu.liveHz = targetHz;
	gDpu.dfpsReady = true;
	gDpu.dfpsGen++;
	const uint32_t gen = gDpu.dfpsGen;
	dfpsLockRelease();
	printf("HES DPU: panel switched to %uHz (sent=%u lp=%u measured=%uHz gen=%u)\n",
	       targetHz, sent, dsiLpModeEnabled() ? 1U : 0U, measured, gen);
	if (notifyGop && baldur_gop_panel_rate_changed) {
		baldur_gop_panel_rate_changed(targetHz, gen, 0);
	}
	return 0;
}

static void logDpuClockProbeOnce(void)
{
	uint32_t probeArg = 1U;
	(void)PE_parse_boot_argn("dpu-clk-probe", &probeArg, sizeof(probeArg));
	if (probeArg == 0U) {
		return;
	}

	/* Part A: Measure active DSI0 pixel burst duration (xfer_us) and frame period (period_us). */
	uint32_t xferUs = 0U, periodUs = 0U;
	dsiLockAcquire();
	uintptr_t dsiVa = ensureDsi0Locked();
	if (dsiVa) {
		uint64_t tStart = 0ULL, tEnd = 0ULL, tNext = 0ULL;
		bool prevBusy = (rd(dsiVa, HES_DSI_STATUS_OFF) & HES_DSI_STATUS_CMD_MDP_BUSY) != 0U;
		for (unsigned i = 0U; i < 2500U; ++i) {
			IODelay(10);
			const bool busy = (rd(dsiVa, HES_DSI_STATUS_OFF) & HES_DSI_STATUS_CMD_MDP_BUSY) != 0U;
			if (!prevBusy && busy) {
				if (tStart == 0ULL) {
					tStart = mach_absolute_time();
				} else if (tEnd != 0ULL) {
					tNext = mach_absolute_time();
					break;
				}
			} else if (prevBusy && !busy && tStart != 0ULL && tEnd == 0ULL) {
				tEnd = mach_absolute_time();
			}
			prevBusy = busy;
		}
		if (tStart != 0ULL && tEnd > tStart) {
			uint64_t ns = 0ULL;
			absolutetime_to_nanoseconds(tEnd - tStart, &ns);
			xferUs = static_cast<uint32_t>(ns / 1000ULL);
		}
		if (tStart != 0ULL && tNext > tStart) {
			uint64_t ns = 0ULL;
			absolutetime_to_nanoseconds(tNext - tStart, &ns);
			periodUs = static_cast<uint32_t>(ns / 1000ULL);
		}
	}
	dsiLockRelease();

	/* Part B: Read-only DSI0 PHY/PLL snapshot (16 KiB-aligned 0x09AC0000+0x4000). */
	uint32_t phy0 = 0U, phy24 = 0U, phy2c = 0U;
	uint32_t pll0 = 0U, pll24 = 0U, pll90 = 0U;
	uint32_t pllDec = 0U, pllFrL = 0U, pllFrM = 0U, pllFrH = 0U, pllOut = 0U;
	MapWin phyWin;
	if (mapMmio(phyWin, 0x09AC0000ULL, 0x4000ULL)) {
		phy0   = rd(phyWin.va, 0x1000U);
		phy24  = rd(phyWin.va, 0x1024U);
		phy2c  = rd(phyWin.va, 0x102CU);
		pll0   = rd(phyWin.va, 0x1500U);
		pll24  = rd(phyWin.va, 0x1524U);
		pll90  = rd(phyWin.va, 0x1590U);
		pllDec = rd(phyWin.va, 0x15CCU);
		pllFrL = rd(phyWin.va, 0x15D0U);
		pllFrM = rd(phyWin.va, 0x15D4U);
		pllFrH = rd(phyWin.va, 0x15D8U);
		pllOut = rd(phyWin.va, 0x15E8U);
		unmapMmio(phyWin);
	}

	/* Part C: Read-only DISPCC snapshot (0x09BA2000 mapped 16 KiB-aligned at 0x09BA0000+0x8000). */
	uint32_t mdpCmd = 0U, mdpCfg = 0U;
	uint32_t p0[4] = {}, p1[3] = {};
	MapWin dispccWin;
	if (mapMmio(dispccWin, 0x09BA0000ULL, 0x8000ULL)) {
		p0[0]  = rd(dispccWin.va, 0x2000U);
		p0[1]  = rd(dispccWin.va, 0x2004U);
		p0[2]  = rd(dispccWin.va, 0x2008U);
		p0[3]  = rd(dispccWin.va, 0x2010U);
		p1[0]  = rd(dispccWin.va, 0x3000U);
		p1[1]  = rd(dispccWin.va, 0x3004U);
		p1[2]  = rd(dispccWin.va, 0x3008U);
		mdpCmd = rd(dispccWin.va, 0x4074U);
		mdpCfg = rd(dispccWin.va, 0x4078U);
		unmapMmio(dispccWin);
	}

	printf("HES DPU: clk-probe hz=%u xfer_us=%u period_us=%u mdp_rcg=%x/%x pll0=%x/%x/%x/%x pll1=%x/%x/%x\n",
	       gDpu.liveHz, xferUs, periodUs, mdpCmd, mdpCfg,
	       p0[0], p0[1], p0[2], p0[3], p1[0], p1[1], p1[2]);
	printf("HES DPU: dsi0-pll phy=%x/%x/%x pll0=%x div=%x lock=%x dec=%x frac=%x/%x/%x outdiv=%x\n",
	       phy0, phy24, phy2c, pll0, pll24, pll90, pllDec, pllFrL, pllFrM, pllFrH, pllOut);
}

static void maybeUnlockAutorefAndSwitchHz(void)
{
	if (gDpu.intfIdx < 0 || !gDpu.mdss.va) {
		return;
	}
	uint32_t arArg = 1U;
	(void)PE_parse_boot_argn("dpu-autoref", &arArg, sizeof(arArg));
	const uint32_t ar0 = rd(gDpu.mdss.va, gDpu.intfOff + HES_DPU_TEAR_AUTOREF);
	gDpu.autorefReg = ar0;
	gDpu.hwHzBefore = measureIntfHz(200U);
	gDpu.hwHzAfter  = gDpu.hwHzBefore;

	if (arArg == 1U && (ar0 & 0x80000000U) != 0U && (ar0 & 0xFFFFU) > 1U) {
		wr(gDpu.mdss.va, gDpu.intfOff + HES_DPU_TEAR_AUTOREF, 0x80000001U);
		const uint32_t hzAfter = measureIntfHz(200U);
		if (hzAfter == 0U) {
			wr(gDpu.mdss.va, gDpu.intfOff + HES_DPU_TEAR_AUTOREF, ar0);
			printf("HES DPU: autoref 1:1 reverted (ar0=0x%x)\n", ar0);
		} else {
			gDpu.autorefReg = rd(gDpu.mdss.va, gDpu.intfOff + HES_DPU_TEAR_AUTOREF);
			gDpu.hwHzAfter  = hzAfter;
			printf("HES DPU: autoref 1:1 ACTIVE (0x%x->0x%x hwHz=%u->%u)\n",
			       ar0, gDpu.autorefReg, gDpu.hwHzBefore, gDpu.hwHzAfter);
		}
	}

	uint32_t targetHz = 185U;
	(void)PE_parse_boot_argn("dpu-hz", &targetHz, sizeof(targetHz));
	if (targetHz == 0U) {
		gDpu.dfpsReady = hes_dsi0_is_cmd_mode_active(nullptr, nullptr);
		printf("HES DPU: dpu-hz=0 keeping boot rate (measured=%uHz dfps=%u)\n",
		       gDpu.hwHzAfter, gDpu.dfpsReady ? 1U : 0U);
		return;
	}
	if (!hes_panel_hz_supported(targetHz)) {
		printf("HES DPU: unsupported dpu-hz=%u, keeping 120Hz\n", targetHz);
		targetHz = 120U;
	}
	uint32_t ctrl = 0U, st = 0U;
	if (!hes_dsi0_is_cmd_mode_active(&ctrl, &st)) {
		printf("HES DPU: DSI0 cmd mode inactive (ctrl=0x%x st=0x%x); skipping %uHz DCS\n",
		       ctrl, st, targetHz);
		return;
	}
	(void)applyPanelHzInternal(targetHz, false);
	logDpuClockProbeOnce();
}

static void sanitizeStrayDsi(uint64_t pa, unsigned idx)
{
	MapWin dsi;
	if (!mapMmio(dsi, pa, HES_DPU_DSI_SIZE)) {
		printf("HES VSYNC-IRQ: stray DSI%u map failed (pa=0x%llx)\n",
		       idx, (unsigned long long)pa);
		return;
	}
	const uint32_t before = rd(dsi.va, HES_DSI_INT_CTRL_OFF);
	wr(dsi.va, HES_DSI_ERR_INT_MASK0_OFF, 0xFFFFFFFFU);
	wr(dsi.va, HES_DSI_INT_CTRL_OFF, HES_DSI_INT_CTRL_W1C_MASK);
	wr(dsi.va, HES_DSI_INT_CTRL_OFF, 0U);
	const uint32_t after = rd(dsi.va, HES_DSI_INT_CTRL_OFF);
	unmapMmio(dsi);
	printf("HES VSYNC-IRQ: sanitized stray DSI%u INT_CTRL 0x%x->0x%x\n", idx, before, after);
}

static void sanitizeMdssIrqs(uintptr_t mdssVa, uint32_t initMdssSt)
{
	wr(mdssVa, HES_DPU_MDP_INTR_EN, 0U);
	wr(mdssVa, HES_DPU_MDP_INTR2_EN, 0U);
	wr(mdssVa, HES_DPU_MDP_HIST_INTR_EN, 0U);
	for (uint32_t i = 0U; i < HES_DPU_INTF_COUNT; ++i) {
		wr(mdssVa, HES_DPU_INTF_BASE + i * HES_DPU_INTF_STEP + HES_DPU_INTF_INTR_EN_OFF, 0U);
	}
	wr(mdssVa, HES_DPU_INTF1_TEAR_INTR_EN, 0U);
	wr(mdssVa, HES_DPU_INTF2_TEAR_INTR_EN, 0U);

	wr(mdssVa, HES_DPU_MDP_INTR_CLEAR, 0xFFFFFFFFU);
	wr(mdssVa, HES_DPU_MDP_INTR2_CLEAR, 0xFFFFFFFFU);
	wr(mdssVa, HES_DPU_MDP_HIST_INTR_CLEAR, 0xFFFFFFFFU);
	for (uint32_t i = 0U; i < HES_DPU_INTF_COUNT; ++i) {
		wr(mdssVa, HES_DPU_INTF_BASE + i * HES_DPU_INTF_STEP + HES_DPU_INTF_INTR_CLR_OFF, 0xFFFFFFFFU);
	}
	wr(mdssVa, HES_DPU_INTF1_TEAR_INTR_CLR, 0xFFFFFFFFU);
	wr(mdssVa, HES_DPU_INTF2_TEAR_INTR_CLR, 0xFFFFFFFFU);

	if ((initMdssSt & HES_DPU_MDSS_HW_INTR_DSI0) != 0U) {
		sanitizeStrayDsi(HES_DPU_DSI0_PA, 0U);
	}
	if ((initMdssSt & HES_DPU_MDSS_HW_INTR_DSI1) != 0U) {
		sanitizeStrayDsi(HES_DPU_DSI1_PA, 1U);
	}
}

/* Primary GICv3 SPI 83 (INTID 115) ISR: O(1), zero locks, zero allocations. */
static void hesMdssVsyncIsr(void *)
{
	__atomic_fetch_add(&gVsyncIrq.isrActive, 1U, __ATOMIC_ACQ_REL);
	const uintptr_t mdssVa = gDpu.mdss.va;
	if (!mdssVa ||
	    __atomic_load_n(&gVsyncIrq.enabled, __ATOMIC_ACQUIRE) == 0U ||
	    __atomic_load_n(&gVsyncIrq.sleeping, __ATOMIC_ACQUIRE) != 0U ||
	    __atomic_load_n(&gVsyncIrq.stats.storm_tripped, __ATOMIC_ACQUIRE) != 0U) {
		if (mdssVa) {
			wr(mdssVa, HES_DPU_INTF1_TEAR_INTR_EN, 0U);
		}
		if (armcpu_spi_mask) {
			(void)armcpu_spi_mask(HES_DPU_MDSS_INTID, true);
		}
		__atomic_fetch_sub(&gVsyncIrq.isrActive, 1U, __ATOMIC_RELEASE);
		return;
	}

	const uint32_t tearSt = rd(mdssVa, HES_DPU_INTF1_TEAR_INTR_ST);
	if (tearSt != 0U) {
		wr(mdssVa, HES_DPU_INTF1_TEAR_INTR_CLR, tearSt);
	}

	uint64_t absNow = 0ULL;
	uint64_t contNow = 0ULL;
	uint32_t frame = 0U;
	uint32_t rdptr = 0U;
	if ((tearSt & gVsyncIrq.targetMask) != 0U) {
		absNow  = mach_absolute_time();
		contNow = mach_continuous_time();
		frame   = rd(mdssVa, HES_DPU_INTF1_BASE + HES_DPU_INTF_FRAMES);
		rdptr   = rd(mdssVa, HES_DPU_INTF1_BASE + HES_DPU_TEAR_RDPTR) & 0xFFFFU;
	}

	__atomic_fetch_add(&gVsyncIrq.seq, 1U, __ATOMIC_ACQ_REL);
	const enum hes_dpu_vsync_isr_action act = hes_dpu_vsync_stats_step(
	    &gVsyncIrq.stats, tearSt, absNow, contNow, gVsyncIrq.ticksPerSec, frame, rdptr);
	__atomic_fetch_add(&gVsyncIrq.seq, 1U, __ATOMIC_RELEASE);

	if (act == HES_DPU_VSYNC_ACT_VBLANK) {
		void (*cb)(void *) = __atomic_load_n(&gVsyncIrq.cb, __ATOMIC_ACQUIRE);
		if (cb) {
			cb(gVsyncIrq.ctx);
		}
		void (*pcb)(void) = __atomic_load_n(&gVsyncIrq.paceCb, __ATOMIC_ACQUIRE);
		if (pcb) {
			pcb();
		}
		if (baldur_a840_kick_display) {
			baldur_a840_kick_display();
		}
	} else if (act == HES_DPU_VSYNC_ACT_SPURIOUS) {
		const uint32_t st1 = rd(mdssVa, HES_DPU_MDP_INTR_STATUS);
		if (st1 != 0U) wr(mdssVa, HES_DPU_MDP_INTR_CLEAR, st1);
		const uint32_t st2 = rd(mdssVa, HES_DPU_MDP_INTR2_STATUS);
		if (st2 != 0U) wr(mdssVa, HES_DPU_MDP_INTR2_CLEAR, st2);
		const uint32_t sth = rd(mdssVa, HES_DPU_MDP_HIST_INTR_STATUS);
		if (sth != 0U) wr(mdssVa, HES_DPU_MDP_HIST_INTR_CLEAR, sth);
		const uint32_t sti1 = rd(mdssVa, HES_DPU_INTF1_BASE + HES_DPU_INTF_INTR_ST_OFF);
		if (sti1 != 0U) wr(mdssVa, HES_DPU_INTF1_BASE + HES_DPU_INTF_INTR_CLR_OFF, sti1);
		const uint32_t stt2 = rd(mdssVa, HES_DPU_INTF2_TEAR_INTR_ST);
		if (stt2 != 0U) wr(mdssVa, HES_DPU_INTF2_TEAR_INTR_CLR, stt2);
	} else if (act == HES_DPU_VSYNC_ACT_STORM) {
		wr(mdssVa, HES_DPU_INTF1_TEAR_INTR_EN, 0U);
		wr(mdssVa, HES_DPU_INTF1_TEAR_INTR_CLR, 0xFFFFFFFFU);
		if (armcpu_spi_mask) {
			(void)armcpu_spi_mask(HES_DPU_MDSS_INTID, true);
		}
		__atomic_store_n(&gVsyncIrq.enabled, 0U, __ATOMIC_RELEASE);
	}
	__atomic_fetch_sub(&gVsyncIrq.isrActive, 1U, __ATOMIC_RELEASE);
}

static void drainVsyncIsr(void)
{
	for (int i = 0; i < 200; ++i) {
		if (__atomic_load_n(&gVsyncIrq.isrActive, __ATOMIC_ACQUIRE) == 0U) {
			break;
		}
		IODelay(10);
	}
}

static int vsyncIrqEnsureStarted(uint32_t mode)
{
	if (__atomic_load_n(&gVsyncIrq.enabled, __ATOMIC_ACQUIRE) != 0U) {
		return 0;
	}
	if (!armcpu_spi_attach || !armcpu_spi_mask) {
		printf("HES VSYNC-IRQ: armcpu_spi_attach/mask unavailable\n");
		return -1;
	}
	const uint32_t mask = hes_dpu_vsync_mode_mask(mode);
	if (mask == 0U) {
		return -2;
	}
	if (!gDpu.mdss.va && !mapMmio(gDpu.mdss, HES_DPU_MDSS_PA, HES_DPU_MDSS_SIZE)) {
		return -1;
	}
	uint64_t freq = 0ULL;
	__asm__ volatile("mrs %0, cntfrq_el0" : "=r"(freq));
	if (freq == 0ULL) {
		freq = 19200000ULL;
	}

	const uintptr_t mdssVa = gDpu.mdss.va;
	const uint32_t initMdssSt = rd(mdssVa, HES_DPU_MDSS_HW_INTR_STATUS);
	const uint32_t initTearSt = rd(mdssVa, HES_DPU_INTF1_TEAR_INTR_ST);
	const uint32_t teEn       = rd(mdssVa, HES_DPU_INTF1_BASE + HES_DPU_TEAR_EN);
	const uint32_t teVsync    = rd(mdssVa, HES_DPU_INTF1_BASE + HES_DPU_TEAR_VSYNC);
	const uint32_t teInit     = rd(mdssVa, HES_DPU_INTF1_BASE + HES_DPU_TEAR_INIT) & 0xFFFFU;
	const uint32_t syncH      = rd(mdssVa, HES_DPU_INTF1_BASE + HES_DPU_TEAR_SYNC_HEIGHT) & 0xFFFFU;
	const uint32_t rdPtrCfg0  = rd(mdssVa, HES_DPU_INTF1_BASE + HES_DPU_TEAR_RD_PTR_IRQ_CFG);
	const uint32_t arReg      = rd(mdssVa, HES_DPU_INTF1_BASE + HES_DPU_TEAR_AUTOREF);

	sanitizeMdssIrqs(mdssVa, initMdssSt);

	uint32_t rdPtrCfg1 = rdPtrCfg0;
	if (mode == HES_DPU_VSYNC_MODE_RD_PTR) {
		const uint32_t wantCfg = hes_dpu_vsync_rdptr_cfg_sanitize_v2(
		    rdPtrCfg0, teInit, syncH, gDpu.height ? gDpu.height : HES_PANEL_HEIGHT);
		if (wantCfg != rdPtrCfg0) {
			wr(mdssVa, HES_DPU_INTF1_BASE + HES_DPU_TEAR_RD_PTR_IRQ_CFG, wantCfg);
			rdPtrCfg1 = rd(mdssVa, HES_DPU_INTF1_BASE + HES_DPU_TEAR_RD_PTR_IRQ_CFG);
		}
	}

	__atomic_fetch_add(&gVsyncIrq.seq, 1U, __ATOMIC_ACQ_REL);
	hes_dpu_vsync_stats_init(&gVsyncIrq.stats, mode, HES_DPU_VSYNC_IRQ_STORM_LIMIT);
	gVsyncIrq.ticksPerSec = freq;
	gVsyncIrq.mode        = mode;
	gVsyncIrq.targetMask  = mask;
	__atomic_store_n(&gVsyncIrq.sleeping, 0U, __ATOMIC_RELEASE);
	__atomic_store_n(&gVsyncIrq.enabled, 1U, __ATOMIC_RELEASE);
	__atomic_fetch_add(&gVsyncIrq.seq, 1U, __ATOMIC_RELEASE);

	wr(mdssVa, HES_DPU_INTF1_TEAR_INTR_CLR, 0xFFFFFFFFU);
	wr(mdssVa, HES_DPU_INTF1_TEAR_INTR_EN, mask);

	IOReturn rc = kIOReturnSuccess;
	if (gVsyncIrq.spiAttached == 0U) {
		uint32_t rb = 0U;
		uint64_t router = 0ULL;
		rc = armcpu_spi_attach(HES_DPU_MDSS_INTID, false, &hesMdssVsyncIsr, nullptr, &rb, &router);
		if (rc != kIOReturnSuccess) {
			wr(mdssVa, HES_DPU_INTF1_TEAR_INTR_EN, 0U);
			__atomic_store_n(&gVsyncIrq.enabled, 0U, __ATOMIC_RELEASE);
			printf("HES VSYNC-IRQ: attach FAILED rc=0x%x intid=%u\n", (unsigned)rc, HES_DPU_MDSS_INTID);
			return (int)rc;
		}
		gVsyncIrq.spiAttached  = 1U;
		gVsyncIrq.attachRb     = rb;
		gVsyncIrq.attachRouter = router;
	} else {
		rc = armcpu_spi_mask(HES_DPU_MDSS_INTID, false);
		if (rc != kIOReturnSuccess) {
			wr(mdssVa, HES_DPU_INTF1_TEAR_INTR_EN, 0U);
			__atomic_store_n(&gVsyncIrq.enabled, 0U, __ATOMIC_RELEASE);
			return (int)rc;
		}
	}
	printf("HES VSYNC-IRQ: ACTIVE intid=%u mode=%u mask=0x%x mdss=0x%x tear=0x%x te_en=0x%x te_vsync=0x%x te_init=%u sync_h=0x%x rd_cfg=%u->%u ar=0x%x\n",
	       HES_DPU_MDSS_INTID, mode, mask, initMdssSt, initTearSt, teEn, teVsync, teInit, syncH,
	       rdPtrCfg0, rdPtrCfg1, arReg);
	return 0;
}

} // namespace

/* ---- Internal DSI0 FIFO helpers ---- */
extern "C" bool
hes_dsi0_is_cmd_mode_active(uint32_t *ctrl_out, uint32_t *st_out)
{
	dsiLockAcquire();
	uintptr_t b = ensureDsi0Locked();
	bool active = false;
	uint32_t ctrl = 0U, st = 0U;
	if (b) {
		ctrl = rd(b, HES_DSI_CTRL_OFF);
		st   = rd(b, HES_DSI_STATUS_OFF);
		active = ((ctrl & (HES_DSI_CTRL_ENABLE | HES_DSI_CTRL_CMD_EN)) ==
		          (HES_DSI_CTRL_ENABLE | HES_DSI_CTRL_CMD_EN));
	}
	dsiLockRelease();
	if (ctrl_out) *ctrl_out = ctrl;
	if (st_out)   *st_out   = st;
	return active;
}

extern "C" bool
hes_dsi0_send_dcs_short(uint8_t reg, uint8_t val)
{
	const uint32_t pkt = hes_dsi_pack_dcs_short(0U, reg, val, true);
	dsiLockAcquire();
	const bool ok = dsi0SendFifoLocked(pkt, 0U, 4U, nullptr, nullptr);
	dsiLockRelease();
	return ok;
}

extern "C" bool
hes_dsi0_send_dcs_bl_14bit_ex(uint16_t level_14bit, uint32_t *ctrl_out, uint32_t *st_out,
                              bool *triggered_out)
{
	/* Only the 0x51 packet counts: selecting page 0 does not change the panel. */
	if (triggered_out) *triggered_out = false;
	if (level_14bit > HES_BL_DBV_MAX) {
		level_14bit = HES_BL_DBV_MAX;
	}
	const uint32_t page0 = hes_dsi_pack_dcs_short(0U, 0xFEU, 0x00U, true);
	uint8_t pkt[8];
	(void)hes_dsi_build_dcs_bl_14bit(level_14bit, pkt);
	const uint32_t w0 = (uint32_t)pkt[0] | ((uint32_t)pkt[1] << 8) |
	                    ((uint32_t)pkt[2] << 16) | ((uint32_t)pkt[3] << 24);
	const uint32_t w1 = (uint32_t)pkt[4] | ((uint32_t)pkt[5] << 8) |
	                    ((uint32_t)pkt[6] << 16) | ((uint32_t)pkt[7] << 24);

	dsiLockAcquire();
	const bool ok1 = dsi0SendFifoLocked(page0, 0U, 4U, ctrl_out, st_out);
	const bool ok2 = ok1 && dsi0SendFifoLocked(w0, w1, 8U, ctrl_out, st_out, triggered_out);
	dsiLockRelease();
	return ok2;
}

extern "C" bool
hes_dsi0_send_dcs_bl_14bit(uint16_t level_14bit, uint32_t *ctrl_out, uint32_t *st_out)
{
	return hes_dsi0_send_dcs_bl_14bit_ex(level_14bit, ctrl_out, st_out, nullptr);
}

/* ---- BaldurDpuDisplay.h C ABI ---- */
extern "C" bool
baldur_dpu_direct_start(uint64_t panel_pa, uint32_t width, uint32_t height,
                        uint32_t stride, uint32_t mode)
{
	if (gDpu.live || gDpu.tried || mode == 0U) {
		return gDpu.live;
	}
	gDpu.tried  = true;
	gDpu.panel  = static_cast<uint32_t>(panel_pa);
	gDpu.width  = width;
	gDpu.height = height;
	gDpu.stride = stride;
	gDpu.flipSync = 0U;
	(void)PE_parse_boot_argn("dpu-flip-sync", &gDpu.flipSync, sizeof(gDpu.flipSync));

	if ((!gDpu.mdss.va && !mapMmio(gDpu.mdss, HES_DPU_MDSS_PA, HES_DPU_MDSS_SIZE)) ||
	    (!gDpu.smmu.va && !mapMmio(gDpu.smmu, HES_DPU_SMMU_PA, HES_DPU_SMMU_SIZE))) {
		snprintf(gDpu.status, sizeof(gDpu.status), "refused:mmio-map");
		printf("HES DPU: REFUSED MMIO map failed\n");
		return false;
	}

	struct hes_dpu_vig_regs vig[2] = {};
	for (unsigned p = 0U; p < 2U; ++p) {
		const uint32_t r = kVigRec0[p];
		vig[p].addr   = rd(gDpu.mdss.va, r + HES_DPU_REC_ADDR);
		vig[p].stride = rd(gDpu.mdss.va, r + HES_DPU_REC_STRIDE);
		vig[p].size   = rd(gDpu.mdss.va, r + HES_DPU_REC_SIZE);
		vig[p].xy     = rd(gDpu.mdss.va, r + HES_DPU_REC_XY);
	}

	struct hes_dpu_ctl_regs ctls[HES_DPU_CTL_COUNT] = {};
	for (unsigned c = 0U; c < HES_DPU_CTL_COUNT; ++c) {
		const uint32_t co = HES_DPU_CTL_BASE + c * HES_DPU_CTL_STEP;
		ctls[c].layer0       = rd(gDpu.mdss.va, co + HES_DPU_CTL_LAYER0);
		ctls[c].layer1       = rd(gDpu.mdss.va, co + HES_DPU_CTL_LAYER1);
		ctls[c].top          = rd(gDpu.mdss.va, co + HES_DPU_CTL_TOP);
		ctls[c].flush        = rd(gDpu.mdss.va, co + HES_DPU_CTL_FLUSH);
		ctls[c].intf_active  = rd(gDpu.mdss.va, co + HES_DPU_CTL_INTF_ACTIVE);
		ctls[c].fetch_active = rd(gDpu.mdss.va, co + HES_DPU_CTL_FETCH_ACTIVE);
	}

	uint32_t if_f0[HES_DPU_INTF_COUNT] = {}, if_p0[HES_DPU_INTF_COUNT] = {};
	for (unsigned i = 0U; i < HES_DPU_INTF_COUNT; ++i) {
		const uint32_t io = HES_DPU_INTF_BASE + i * HES_DPU_INTF_STEP;
		if_f0[i] = rd(gDpu.mdss.va, io + HES_DPU_INTF_FRAMES);
		if_p0[i] = rd(gDpu.mdss.va, io + HES_DPU_TEAR_RDPTR);
	}
	IOSleep(25);
	for (unsigned i = 0U; i < HES_DPU_INTF_COUNT; ++i) {
		const uint32_t io = HES_DPU_INTF_BASE + i * HES_DPU_INTF_STEP;
		const uint32_t f1 = rd(gDpu.mdss.va, io + HES_DPU_INTF_FRAMES);
		const uint32_t p1 = rd(gDpu.mdss.va, io + HES_DPU_TEAR_RDPTR);
		if (gDpu.intfIdx < 0 && f1 != 0xFFFFFFFFU && (f1 != if_f0[i] || p1 != if_p0[i])) {
			gDpu.intfIdx = (int)i;
			gDpu.intfOff = io;
		}
	}

	gDpu.ctlIdx = hes_dpu_pick_active_ctl(ctls);
	if (gDpu.ctlIdx >= 0) {
		gDpu.ctlOff = HES_DPU_CTL_BASE + static_cast<uint32_t>(gDpu.ctlIdx) * HES_DPU_CTL_STEP;
	}

	const uint32_t id0 = rd(gDpu.smmu.va, 0x20U);
	const uint32_t id1 = rd(gDpu.smmu.va, 0x24U);
	const uint32_t nsmr = id0 & 0xFFU;
	const uint32_t ncb  = id1 & 0xFFU;
	const uint32_t page = (id1 & (1U << 31)) ? 0x10000U : 0x1000U;
	const uint32_t numpage = 1U << (((id1 >> 28) & 7U) + 1U);
	const bool smmuGeomOk = ((id1 >> 31) == 0U && nsmr > 0U && ncb >= 3U && ncb <= 128U &&
	    numpage <= 128U && static_cast<uint64_t>(numpage + ncb) * page <= HES_DPU_SMMU_SIZE);

	uint32_t smrs[128] = {}, s2crs[128] = {}, sctlrs[128] = {};
	const uint32_t scan = (nsmr < 128U) ? nsmr : 128U;
	uint32_t smrIdx = ~0U, oldS2cr = 0U, oldBank = ~0U;
	uint32_t oldCbar = 0U, oldCba2r = 0U, oldSctlr = 0U;
	if (smmuGeomOk) {
		for (uint32_t i = 0U; i < scan; ++i) {
			smrs[i]  = rd(gDpu.smmu.va, 0x800U + 4U * i);
			s2crs[i] = rd(gDpu.smmu.va, 0xC00U + 4U * i);
		}
		for (uint32_t b = 0U; b < ncb; ++b) {
			sctlrs[b] = rd(gDpu.smmu.va, (numpage + b) * page);
		}
		oldBank = hes_dpu_find_smr_bank(smrs, s2crs, scan, ncb, HES_DPU_SMMU_SID, &smrIdx, &oldS2cr);
		if (oldBank == ~0U) {
			oldBank = hes_dpu_find_smr_bank(smrs, s2crs, scan, ncb, HES_DPU_SMMU_SID_ALT, &smrIdx, &oldS2cr);
		}
		if (oldBank < ncb) {
			oldCbar  = rd(gDpu.smmu.va, 0x1000U + 4U * oldBank);
			oldCba2r = rd(gDpu.smmu.va, 0x1800U + 4U * oldBank);
			oldSctlr = sctlrs[oldBank];
		}
	}

	snprintf(gDpu.census, sizeof(gDpu.census),
	         "V0=%x/s%u/sz%x/xy%x V1=%x/s%u/xy%x ctl=%d intf=%d cb%u(%x/%x/%x)",
	         vig[0].addr, vig[0].stride & 0xFFFFU, vig[0].size, vig[0].xy,
	         vig[1].addr, vig[1].stride & 0xFFFFU, vig[1].xy, gDpu.ctlIdx, gDpu.intfIdx,
	         oldBank < ncb ? oldBank : 999U, oldCbar, oldCba2r, oldSctlr);
	printf("HES DPU: census %s\n", gDpu.census);

	/* Step 1 (runs for BOTH mode 1 landscape and mode 2 portrait zero-copy):
	 * unlock 1:1 TE autorefresh and switch OLED panel to dpu-hz (default 240 Hz). */
	maybeUnlockAutorefAndSwitchHz();

	if (mode < 2U) {
		snprintf(gDpu.status, sizeof(gDpu.status), "census-only(hz=%u,meas=%u,ar=%x)",
		         gDpu.liveHz, gDpu.hwHzAfter, gDpu.autorefReg);
		return false;
	}

	if (!hes_dpu_validate_vig_pair(width, height, stride, gDpu.panel, vig)) {
		snprintf(gDpu.status, sizeof(gDpu.status), "refused:vig-mismatch(hz=%u)", gDpu.liveHz);
		printf("HES DPU: REFUSED VIG geometry mismatch (want pa=%#llx %ux%u s=%u)\n",
		       (unsigned long long)panel_pa, width, height, stride);
		return false;
	}
	if (gDpu.ctlIdx < 0) {
		snprintf(gDpu.status, sizeof(gDpu.status), "refused:no-active-ctl(hz=%u)", gDpu.liveHz);
		return false;
	}
	if (!smmuGeomOk || oldBank >= ncb) {
		snprintf(gDpu.status, sizeof(gDpu.status), "refused:no-smr(hz=%u)", gDpu.liveHz);
		printf("HES DPU: REFUSED no unique SMR for SID=0x%x (geom=%d nsmr=%u ncb=%u)\n",
		       HES_DPU_SMMU_SID, smmuGeomOk ? 1 : 0, nsmr, ncb);
		return false;
	}

	const uint32_t newBank = hes_dpu_pick_free_bank(smrs, s2crs, scan, sctlrs, ncb);
	if (newBank >= ncb) {
		snprintf(gDpu.status, sizeof(gDpu.status), "refused:no-free-cb(hz=%u)", gDpu.liveHz);
		return false;
	}

	gDpu.oldBank = oldBank;
	gDpu.newBank = newBank;
	gDpu.smrIdx  = smrIdx;
	gDpu.oldS2cr = oldS2cr;
	gDpu.cbVa    = gDpu.smmu.va + static_cast<uintptr_t>(numpage + newBank) * page;

	const uint32_t nPages = hes_dpu_pt_total_pages();
	const size_t totalBytes = static_cast<size_t>(nPages) * 0x1000U;
	gDpu.ptBuf = IOBufferMemoryDescriptor::inTaskWithPhysicalMask(
	    kernel_task,
	    static_cast<IOOptionBits>(kIOMemoryPhysicallyContiguous) | static_cast<IOOptionBits>(kIODirectionInOut),
	    totalBytes, 0x000000FFFFFFF000ULL);
	if (!gDpu.ptBuf || gDpu.ptBuf->prepare(kIODirectionInOut) != kIOReturnSuccess) {
		snprintf(gDpu.status, sizeof(gDpu.status), "refused:pt-alloc(%u)", nPages);
		return false;
	}
	IOByteCount segLen = 0;
	gDpu.ptPa = gDpu.ptBuf->getPhysicalSegment(0, &segLen, kIOMemoryMapperNone);
	gDpu.ptVa = reinterpret_cast<uintptr_t>(gDpu.ptBuf->getBytesNoCopy());
	if (!gDpu.ptPa || !gDpu.ptVa || segLen < totalBytes ||
	    !hes_dpu_pt_init_tables(reinterpret_cast<uint64_t *>(gDpu.ptVa), gDpu.ptPa, gDpu.panel)) {
		snprintf(gDpu.status, sizeof(gDpu.status), "refused:pt-init");
		return false;
	}
	cleanRange(gDpu.ptVa, totalBytes);

	/* Program fresh high bank completely offline before switching S2CR[smrIdx] */
	wr(gDpu.smmu.va, 0x1800U + 4U * newBank, HES_DPU_SMMU_CBA2R_VA64);
	wr(gDpu.smmu.va, 0x1000U + 4U * newBank, HES_DPU_SMMU_CBAR_S1_BYP);
	wr(gDpu.cbVa, 0x10U, HES_DPU_SMMU_TCR2_40BIT);
	wr(gDpu.cbVa, 0x30U, HES_DPU_SMMU_TCR_64GB);
	wr(gDpu.cbVa, 0x20U, static_cast<uint32_t>(gDpu.ptPa & 0xFFFFFFFFULL));
	wr(gDpu.cbVa, 0x24U, static_cast<uint32_t>(gDpu.ptPa >> 32));
	wr(gDpu.cbVa, 0x28U, 0U);
	wr(gDpu.cbVa, 0x2CU, 0U);
	wr(gDpu.cbVa, 0x38U, HES_DPU_SMMU_MAIR0);
	wr(gDpu.cbVa, 0x3CU, 0U);
	tlbInvalidate(gDpu.cbVa);
	wr(gDpu.cbVa, 0x58U, rd(gDpu.cbVa, 0x58U));
	wr(gDpu.cbVa, 0x00U, HES_DPU_SMMU_SCTLR_ON);

	const uint32_t rbSctlr = rd(gDpu.cbVa, 0x00U);
	if ((rbSctlr & 1U) == 0U) {
		wr(gDpu.cbVa, 0x00U, 0U);
		snprintf(gDpu.status, sizeof(gDpu.status), "refused:cb%u-rb=%x", newBank, rbSctlr);
		return false;
	}

	const uint32_t newS2cr = (oldS2cr & ~0xFFU) | newBank;
	const uint32_t f0 = (gDpu.intfIdx >= 0) ? rd(gDpu.mdss.va, gDpu.intfOff + HES_DPU_INTF_FRAMES) : 0U;
	const uint32_t p0 = (gDpu.intfIdx >= 0) ? rd(gDpu.mdss.va, gDpu.intfOff + HES_DPU_TEAR_RDPTR) : 0U;
	wr(gDpu.smmu.va, 0xC00U + 4U * smrIdx, newS2cr);
	const uint32_t rbS2cr = rd(gDpu.smmu.va, 0xC00U + 4U * smrIdx);
	if ((rbS2cr & 0xFFU) != newBank) {
		bankBack();
		snprintf(gDpu.status, sizeof(gDpu.status), "refused:s2cr%u-rb=%x", smrIdx, rbS2cr);
		return false;
	}

	for (int i = 0; i < 100; ++i) {
		IOSleep(1);
		if (rd(gDpu.cbVa, 0x58U) & HES_DPU_SMMU_FSR_FAULT) break;
	}
	const uint32_t fsr = rd(gDpu.cbVa, 0x58U);
	const uint32_t f1 = (gDpu.intfIdx >= 0) ? rd(gDpu.mdss.va, gDpu.intfOff + HES_DPU_INTF_FRAMES) : 1U;
	const uint32_t p1 = (gDpu.intfIdx >= 0) ? rd(gDpu.mdss.va, gDpu.intfOff + HES_DPU_TEAR_RDPTR) : 1U;
	if ((fsr & HES_DPU_SMMU_FSR_FAULT) != 0U || (gDpu.intfIdx >= 0 && f1 == f0 && p1 == p0)) {
		const uint32_t farHi = rd(gDpu.cbVa, 0x64U);
		const uint32_t farLo = rd(gDpu.cbVa, 0x60U);
		bankBack();
		snprintf(gDpu.status, sizeof(gDpu.status), "reverted:cb%u-fsr=%x-far=%x%08x", newBank, fsr, farHi, farLo);
		printf("HES DPU: FAULT/STALL on CB%u FSR=%08x FAR=%08x%08x f=%u->%u; reverted to CB%u\n",
		       newBank, fsr, farHi, farLo, f0, f1, oldBank);
		return false;
	}

	uint32_t flushRem = 0U;
	if (!probeFlushMode(&flushRem) || (rd(gDpu.cbVa, 0x58U) & HES_DPU_SMMU_FSR_FAULT) != 0U) {
		const uint32_t fsr2 = rd(gDpu.cbVa, 0x58U);
		bankBack();
		snprintf(gDpu.status, sizeof(gDpu.status), "reverted:ctl%d-flush=%x-fsr=%x", gDpu.ctlIdx, flushRem, fsr2);
		printf("HES DPU: CTL%d flush probe failed (rem=%08x fsr=%08x); reverted to CB%u\n",
		       gDpu.ctlIdx, flushRem, fsr2, oldBank);
		return false;
	}

	gDpu.live = true;
	__atomic_store_n(&native_ufs_dpu_state,
	                 (1U << 31) | (static_cast<uint32_t>(gDpu.ctlIdx) << 16) |
	                 (gDpu.needCtlStart ? 0x100U : 0U) | gDpu.newBank,
	                 __ATOMIC_RELEASE);
	snprintf(gDpu.status, sizeof(gDpu.status),
	         "ACTIVE(cb=%u<-%u,smr=%u,ctl=%d,mask=0x%x,start=%u,hz=%u,meas=%u,ar=%x,sync=%u)",
	         gDpu.newBank, gDpu.oldBank, gDpu.smrIdx, gDpu.ctlIdx, gDpu.flushMask,
	         gDpu.needCtlStart ? 1U : 0U, gDpu.liveHz, gDpu.hwHzAfter, gDpu.autorefReg,
	         gDpu.flipSync ? 1U : 0U);
	printf("HES DPU: %s\n", gDpu.status);
	return true;
}

extern "C" uint32_t
native_ufs_dpu_map(unsigned slot, const uint64_t *pages, unsigned count)
{
	if (!gDpu.live || !gDpu.ptVa) {
		return 0U;
	}
	uint64_t *pt = reinterpret_cast<uint64_t *>(gDpu.ptVa);
	const uint32_t iova = hes_dpu_pt_map_slot(pt, slot, pages, count);
	if (!iova) {
		return 0U;
	}
	const uintptr_t l3Va = gDpu.ptVa +
	    static_cast<uintptr_t>(HES_DPU_PT_L3_FIRST_PAGE + slot * HES_DPU_SLOT_L3_PER_SLOT) * 0x1000U;
	cleanRange(l3Va, static_cast<size_t>(HES_DPU_SLOT_PAGES) * sizeof(uint64_t));
	tlbInvalidate(gDpu.cbVa);
	return iova;
}

extern "C" bool
baldur_dpu_faulted(void)
{
	if (!gDpu.live) {
		return true;
	}
	const uint32_t fsr = rd(gDpu.cbVa, 0x58U);
	if ((fsr & HES_DPU_SMMU_FSR_FAULT) == 0U) {
		return false;
	}
	gDpu.faults++;
	const uint32_t farHi = rd(gDpu.cbVa, 0x64U);
	const uint32_t farLo = rd(gDpu.cbVa, 0x60U);
	printf("HES DPU: SMMU FAULT #%u FSR=%08x FAR=%08x%08x; reverting to CB%u/GOP\n",
	       gDpu.faults, fsr, farHi, farLo, gDpu.oldBank);
	snprintf(gDpu.status, sizeof(gDpu.status), "fault-reverted(#%u,fsr=%x,far=%x%08x)",
	         gDpu.faults, fsr, farHi, farLo);
	gDpu.live = false;
	__atomic_store_n(&native_ufs_dpu_state, 0U, __ATOMIC_RELEASE);
	writePipesAndFlush(gDpu.panel, gDpu.stride);
	(void)waitFlushClear(HES_DPU_FLUSH_VIG01, 60);
	bankBack();
	return true;
}

extern "C" bool
baldur_dpu_flip(uint32_t iova, uint32_t stride)
{
	if (!gDpu.live || baldur_dpu_faulted()) {
		return false;
	}
	if (gDpu.flipSync != 0U) {
		(void)waitFlushClear(HES_DPU_FLUSH_VIG01, 20);
	}
	writePipesAndFlush(iova, stride ? stride : gDpu.stride);
	if (gDpu.flipSync != 0U) {
		(void)waitFlushClear(HES_DPU_FLUSH_VIG01, 20);
	}
	gDpu.flips++;
	if (gDpu.flips == 1U || gDpu.flips == 60U) {
		struct hes_dpu_vsync_snap snap = {};
		hes_dpu_vsync_stats_to_snap(&gVsyncIrq.stats, &snap);
		printf("HES DPU: flip#%u iova=0x%x stride=%u vig0=0x%x flush=0x%x irq_cnt=%llu dt_us=%u sp=%u\n",
		       gDpu.flips, iova, stride ? stride : gDpu.stride,
		       rd(gDpu.mdss.va, HES_DPU_VIG0_REC0 + HES_DPU_REC_ADDR),
		       rd(gDpu.mdss.va, gDpu.ctlOff + HES_DPU_CTL_FLUSH),
		       (unsigned long long)snap.count, snap.dt_last_us, snap.spurious);
	}
	return true;
}

extern "C" bool
baldur_dpu_flush_pending(uint32_t *raw_flush)
{
	if (!gDpu.live || baldur_dpu_faulted()) {
		if (raw_flush) *raw_flush = 0U;
		return false;
	}
	const uint32_t fl = rd(gDpu.mdss.va, gDpu.ctlOff + HES_DPU_CTL_FLUSH);
	if (raw_flush) *raw_flush = fl;
	return (fl & HES_DPU_FLUSH_VIG01) != 0U;
}

extern "C" uint32_t
baldur_dpu_vig0_addr(void)
{
	return gDpu.mdss.va ? rd(gDpu.mdss.va, HES_DPU_VIG0_REC0 + HES_DPU_REC_ADDR) : 0U;
}

extern "C" uint32_t
baldur_dpu_panel_iova(void)
{
	return gDpu.panel;
}

extern "C" uint32_t
baldur_dpu_panel_epoch(void)
{
	return __atomic_load_n(&gDpu.epoch, __ATOMIC_ACQUIRE);
}

extern "C" uint32_t
baldur_dpu_panel_stride(void)
{
	return gDpu.stride;
}

extern "C" uint32_t
baldur_dpu_live_hz(void)
{
	return __atomic_load_n(&gDpu.liveHz, __ATOMIC_ACQUIRE);
}

extern "C" bool
baldur_dpu_set_refresh_hz(uint32_t target_hz)
{
	return baldur_dpu_refresh_set_ex(target_hz, true) == 0;
}

extern "C" int
baldur_dpu_refresh_set(uint32_t target_hz)
{
	return baldur_dpu_refresh_set_ex(target_hz, true);
}

extern "C" int
baldur_dpu_refresh_set_ex(uint32_t target_hz, bool notify_gop)
{
	return applyPanelHzInternal(target_hz, notify_gop);
}

extern "C" uint32_t
baldur_dpu_refresh_get(void)
{
	return baldur_dpu_live_hz();
}

extern "C" bool
baldur_dpu_dfps_ready(void)
{
	return gDpu.dfpsReady;
}

extern "C" uint32_t
baldur_dpu_dfps_gen(void)
{
	return gDpu.dfpsGen;
}

extern "C" uint32_t
baldur_dpu_dfps_rollbacks(void)
{
	return gDpu.dfpsRollbacks;
}

extern "C" size_t
baldur_dpu_format_timing(char *buf, size_t cap)
{
	if (!buf || cap == 0U) return 0U;
	int n = snprintf(buf, cap, "hz=%u meas=%u ar=0x%x gen=%u rb=%u lp=%u",
	                 gDpu.liveHz, gDpu.hwHzAfter, gDpu.autorefReg,
	                 gDpu.dfpsGen, gDpu.dfpsRollbacks, dsiLpModeEnabled() ? 1U : 0U);
	return (n > 0) ? ((size_t)n < cap ? (size_t)n : cap - 1U) : 0U;
}

extern "C" size_t
baldur_dpu_format_dfps_status(char *buf, size_t cap)
{
	return baldur_dpu_format_timing(buf, cap);
}

extern "C" void
baldur_dpu_display_init(void)
{
	baldur_backlight_start();
}

extern "C" size_t
baldur_dpu_format_diag(char *buf, size_t cap)
{
	if (!buf || cap < 64U) return 0U;
	struct hes_dpu_vsync_snap snap = {};
	hes_dpu_vsync_stats_to_snap(&gVsyncIrq.stats, &snap);
	int n = snprintf(buf, cap,
	                 "HES-DPU13 %s flips=%u faults=%u | irq en=%u mode=%u cnt=%llu sp=%u dt=%u/%u/%u us storm=%u",
	                 gDpu.status, gDpu.flips, gDpu.faults,
	                 __atomic_load_n(&gVsyncIrq.enabled, __ATOMIC_ACQUIRE),
	                 gVsyncIrq.mode, (unsigned long long)snap.count,
	                 snap.spurious, snap.dt_min_us, snap.dt_last_us, snap.dt_max_us,
	                 snap.storm_tripped);
	return (n > 0) ? ((size_t)n < cap ? (size_t)n : cap - 1U) : 0U;
}

extern "C" size_t
baldur_dpu_format_standby_audit(char *buf, size_t cap)
{
	if (buf && cap) buf[0] = '\0';
	return 0U;
}

extern "C" int
baldur_dpu_standby_mode_get(void)
{
	return gDpu.standbyMode;
}

extern "C" int
baldur_dpu_standby_mode_set(int mode)
{
	gDpu.standbyMode = mode;
	return 0;
}

extern "C" void
baldur_dpu_sleep_quiesce(bool entering)
{
	sheng_display_standby_notify(entering);
}

extern "C" int
sheng_dpu_vblank_register(void (*cb)(void *), void *ctx)
{
	if (!cb) {
		__atomic_store_n(&gVsyncIrq.cb, static_cast<void (*)(void *)>(nullptr), __ATOMIC_RELEASE);
		gVsyncIrq.ctx = nullptr;
		return 0;
	}
	uint32_t mode = HES_DPU_VSYNC_MODE_RD_PTR;
	(void)PE_parse_boot_argn("dpu-vblank", &mode, sizeof(mode));
	if (mode == 0U) {
		return -1;
	}
	uint32_t irqMode = HES_DPU_VSYNC_MODE_RD_PTR;
	(void)PE_parse_boot_argn("dpu-vsync-irq", &irqMode, sizeof(irqMode));
	if (hes_dpu_vsync_mode_mask(irqMode) == 0U) {
		irqMode = HES_DPU_VSYNC_MODE_RD_PTR;
	}
	gVsyncIrq.ctx = ctx;
	__atomic_store_n(&gVsyncIrq.cb, cb, __ATOMIC_RELEASE);
	return vsyncIrqEnsureStarted(irqMode);
}

extern "C" void
sheng_dpu_vblank_arm(bool enable)
{
	if (!gDpu.mdss.va || gVsyncIrq.spiAttached == 0U) {
		return;
	}
	if (enable && __atomic_load_n(&gVsyncIrq.sleeping, __ATOMIC_ACQUIRE) == 0U &&
	    __atomic_load_n(&gVsyncIrq.stats.storm_tripped, __ATOMIC_ACQUIRE) == 0U &&
	    gVsyncIrq.targetMask != 0U) {
		wr(gDpu.mdss.va, HES_DPU_INTF1_TEAR_INTR_CLR, 0xFFFFFFFFU);
		wr(gDpu.mdss.va, HES_DPU_INTF1_TEAR_INTR_EN, gVsyncIrq.targetMask);
		__atomic_store_n(&gVsyncIrq.enabled, 1U, __ATOMIC_RELEASE);
		if (armcpu_spi_mask) {
			(void)armcpu_spi_mask(HES_DPU_MDSS_INTID, false);
		}
	} else {
		__atomic_store_n(&gVsyncIrq.enabled, 0U, __ATOMIC_RELEASE);
		wr(gDpu.mdss.va, HES_DPU_INTF1_TEAR_INTR_EN, 0U);
		if (armcpu_spi_mask) {
			(void)armcpu_spi_mask(HES_DPU_MDSS_INTID, true);
		}
		drainVsyncIsr();
	}
}

extern "C" bool
baldur_dpu_pacing_vote(void (*cb)(void))
{
	if (!cb) {
		__atomic_store_n(&gVsyncIrq.paceCb, static_cast<void (*)(void)>(nullptr), __ATOMIC_RELEASE);
		return true;
	}
	__atomic_store_n(&gVsyncIrq.paceCb, cb, __ATOMIC_RELEASE);
	return __atomic_load_n(&gVsyncIrq.enabled, __ATOMIC_ACQUIRE) != 0U &&
	       __atomic_load_n(&gVsyncIrq.stats.storm_tripped, __ATOMIC_ACQUIRE) == 0U;
}

extern "C" uint64_t
sheng_dpu_vblank_last_abs(void)
{
	return __atomic_load_n(&gVsyncIrq.stats.last_abs, __ATOMIC_ACQUIRE);
}

extern "C" void
sheng_display_standby_notify(bool off)
{
	if (off) {
		__atomic_store_n(&gDpu.sleeping, 1U, __ATOMIC_RELEASE);
		__atomic_store_n(&gVsyncIrq.sleeping, 1U, __ATOMIC_RELEASE);
		if (gDpu.mdss.va) {
			wr(gDpu.mdss.va, HES_DPU_INTF1_TEAR_INTR_EN, 0U);
		}
		if (gVsyncIrq.spiAttached != 0U && armcpu_spi_mask) {
			(void)armcpu_spi_mask(HES_DPU_MDSS_INTID, true);
		}
		drainVsyncIsr();
		(void)baldur_backlight_power(false);
	} else {
		__atomic_fetch_add(&gDpu.epoch, 1U, __ATOMIC_ACQ_REL);
		__atomic_store_n(&gDpu.sleeping, 0U, __ATOMIC_RELEASE);
		if (gVsyncIrq.spiAttached != 0U && gDpu.mdss.va &&
		    __atomic_load_n(&gVsyncIrq.stats.storm_tripped, __ATOMIC_ACQUIRE) == 0U &&
		    gVsyncIrq.targetMask != 0U) {
			__atomic_fetch_add(&gVsyncIrq.seq, 1U, __ATOMIC_ACQ_REL);
			hes_dpu_vsync_stats_on_wake(&gVsyncIrq.stats);
			__atomic_fetch_add(&gVsyncIrq.seq, 1U, __ATOMIC_RELEASE);
			wr(gDpu.mdss.va, HES_DPU_INTF1_TEAR_INTR_CLR, 0xFFFFFFFFU);
			wr(gDpu.mdss.va, HES_DPU_INTF1_TEAR_INTR_EN, gVsyncIrq.targetMask);
			__atomic_store_n(&gVsyncIrq.sleeping, 0U, __ATOMIC_RELEASE);
			if (armcpu_spi_mask) {
				(void)armcpu_spi_mask(HES_DPU_MDSS_INTID, false);
			}
		}
		(void)baldur_backlight_power(true);
	}
}

extern "C" bool
sheng_display_standby_wait_awake(void)
{
	return __atomic_load_n(&gDpu.sleeping, __ATOMIC_ACQUIRE) == 0U;
}

/* ---- Optional overlay / multi-layer / external-DP hooks (not enabled on HES-W00) ---- */
extern "C" bool baldur_dpu_request_vig(void) { return false; }
extern "C" bool baldur_dpu_vig_window(uint64_t, uint32_t) { return false; }
extern "C" int  baldur_dpu_sample_vig(uint32_t, uint32_t, uint32_t, uint32_t *addr)
{
	if (addr) *addr = 0U;
	return 0;
}
extern "C" size_t baldur_dpu_format_panel(char *buf, size_t cap, uint64_t, uint32_t, uint32_t, bool)
{
	return baldur_dpu_format_timing(buf, cap);
}
extern "C" size_t baldur_dpu_format_route(char *buf, size_t cap)
{
	if (!buf || cap == 0U) return 0U;
	int n = snprintf(buf, cap, "%s", gDpu.census);
	return (n > 0) ? ((size_t)n < cap ? (size_t)n : cap - 1U) : 0U;
}
extern "C" size_t baldur_dpu_format_overlay(char *buf, size_t cap)
{
	if (buf && cap) buf[0] = '\0';
	return 0U;
}
extern "C" bool baldur_dpu_overlay_ready(void) { return false; }
extern "C" bool baldur_dpu_overlay_present(const struct baldur_dpu_overlay *) { return false; }
extern "C" bool baldur_dpu_overlay_disable(void) { return true; }
extern "C" bool baldur_dpu_layers_caps(struct baldur_dpu_layer_caps *out)
{
	if (out) *out = {};
	return false;
}
extern "C" bool baldur_dpu_layers_probe_pipes(const uint64_t *, uint32_t) { return false; }
extern "C" bool baldur_dpu_layers_present(const struct baldur_dpu_layer_req *, unsigned) { return false; }
extern "C" int  baldur_dpu_layers_try_present(const struct baldur_dpu_layer_req *, unsigned) { return -1; }
extern "C" bool baldur_dpu_layers_disable(void) { return true; }
extern "C" bool baldur_dpu_int_smmu_acquire(void) { return false; }
extern "C" void baldur_dpu_int_smmu_release(void) {}
extern "C" bool baldur_dpu_int_slot_map(unsigned, unsigned, const uint64_t *, uint32_t, uint32_t *out_iova)
{
	if (out_iova) *out_iova = 0U;
	return false;
}
extern "C" void baldur_dpu_int_slot_unmap(unsigned, unsigned) {}
extern "C" size_t baldur_dpu_format_layers(char *buf, size_t cap)
{
	if (buf && cap) buf[0] = '\0';
	return 0U;
}
extern "C" int  baldur_dpu_layers_enable_get(void) { return 0; }
extern "C" int  baldur_dpu_layers_enable_set(int) { return -1; }
extern "C" void baldur_ext_vblank_register(void (*)(uint64_t, uint64_t, void *), void *) {}
extern "C" void baldur_ext_vblank_enable(bool) {}
extern "C" uint32_t baldur_ext_vblank_count(void) { return 0U; }
extern "C" uint32_t baldur_ext_underrun_count(void) { return 0U; }
