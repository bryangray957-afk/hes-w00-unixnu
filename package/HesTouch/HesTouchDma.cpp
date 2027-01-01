// SPDX-License-Identifier: BSD-2-Clause-Patent
/*
 * Honor WIN Tablet (HES-W00 / HNHES-Q, SM8850P) touchscreen (THESCI1500)
 * SE-DMA transport: QUPv3 wrapper 1 SE2 behind Apps SMMU v500, stream 0xA3.
 *
 * The engine only sees two 12 KiB windows with unmapped pages around them. The
 * context bank is the lowest one nobody uses (the display and USB drivers search
 * from the top); anything ambiguous in the census refuses to start.
 *
 * Transfers belong to the touch worker. Stream setup and removal share the
 * Apps SMMU lock with storage, USB and wireless; DMA never holds that lock.
 *
 * QcomGeniSpi contract: the pinned UniXNU gitlink is
 * d73c35bae52f2404477c352239920ca5df8fba01. It returns after both DMA DONE
 * flags, before necessarily observing master idle. Its timeout/IO path issues
 * both DMA FSM resets without waiting for reset completion; we drain below.
 */
#include <IOKit/IOBufferMemoryDescriptor.h>
#include <IOKit/IODeviceMemory.h>
#include <IOKit/IOLib.h>
#include <kern/clock.h>
#include <kern/sched_prim.h>
#include <kern/thread.h>
#include <mach/mach_time.h>
#include <stdint.h>
#include <string.h>
#include <sys/errno.h>

#include "HesTouchProto.h"
#include "../BaldurMacos27Services/HesAppsSmmu.h"

#if !__has_include("GeniSpi.h")
#error "GeniSpi.h not found: initialise the UniXNU drivers/QcomGeniSpi submodule"
#endif
extern "C" {
#include "GeniSpi.h"
}

static_assert(__is_same(decltype(&geni_spi_init), int (*)(struct geni_spi *)),
              "QcomGeniSpi API changed: geni_spi_init");
static_assert(__is_same(decltype(&geni_spi_setup), int (*)(struct geni_spi *, unsigned, unsigned)),
              "QcomGeniSpi API changed: geni_spi_setup");
static_assert(__is_same(decltype(&geni_spi_set_clock), int (*)(struct geni_spi *, unsigned, unsigned, unsigned)),
              "QcomGeniSpi API changed: geni_spi_set_clock");
static_assert(__is_same(decltype(&geni_spi_transfer),
                        int (*)(struct geni_spi *, const uint8_t *, uint8_t *, size_t, int)),
              "QcomGeniSpi API changed: geni_spi_transfer");

namespace {

constexpr uint32_t kPage            = 0x1000U;
constexpr size_t   kAllocBytes      = 0x4000U; /* one 16 KiB logical page; three 4 KiB pages are used */
constexpr uint64_t kPhysicalMask    = 0x0000000FFFFFF000ULL; /* 36-bit output addresses */
constexpr uint32_t kSpiDelayReg     = 0x278U;  /* SE_SPI_PRE_POST_CMD_DLY */
constexpr unsigned kPollLimit       = 100000U; /* at least 100 ms of 1 us polls */
constexpr unsigned kSettlePolls     = 1000U; /* at most 1 ms of extra 1 us delays */

/* Global register space */
constexpr uint32_t smrReg(uint32_t i)   { return 0x800U + 4U * i; }
constexpr uint32_t s2crReg(uint32_t i)  { return 0xC00U + 4U * i; }
constexpr uint32_t cbarReg(uint32_t b)  { return 0x1000U + 4U * b; }
constexpr uint32_t cba2rReg(uint32_t b) { return 0x1800U + 4U * b; }

/* Context bank registers. CB_TLBIALL (0x618) must never be written on this
 * SMMU, so it deliberately has no name here. */
constexpr uint32_t kCbSctlr     = 0x000U;
constexpr uint32_t kCbTcr2      = 0x010U;
constexpr uint32_t kCbTtbr0Lo   = 0x020U;
constexpr uint32_t kCbTtbr0Hi   = 0x024U;
constexpr uint32_t kCbTtbr1Lo   = 0x028U;
constexpr uint32_t kCbTtbr1Hi   = 0x02CU;
constexpr uint32_t kCbTcr       = 0x030U;
constexpr uint32_t kCbMair0     = 0x038U;
constexpr uint32_t kCbMair1     = 0x03CU;
constexpr uint32_t kCbFsr       = 0x058U;
constexpr uint32_t kCbFarLo     = 0x060U;
constexpr uint32_t kCbTlbiAsid  = 0x610U;
constexpr uint32_t kCbTlbSync   = 0x7F0U;
constexpr uint32_t kCbTlbStatus = 0x7F4U;

/* The values HesDpu13.cpp runs with on this SMMU. MAIR index 1 is write-back,
 * which is what hes_touch_smmu_build_tables() selects. */
constexpr uint32_t kCba2rVa64   = 1U;
constexpr uint32_t kCbarStage1  = (1U << 16) | (0xFU << 12) | (3U << 8);
constexpr uint32_t kSctlrOn     = (1U << 12) | (1U << 5) | (1U << 2) | (1U << 1) | 1U;
constexpr uint32_t kTcr         = (1U << 23) | (3U << 12) | (1U << 10) | (1U << 8) | 28U;
constexpr uint32_t kTcr2        = 2U | (7U << 15);
constexpr uint32_t kMair0       = 0x44U | (0xFFU << 8) | (0x04U << 16) | (0xF4U << 24);
constexpr uint32_t kFsrFault    = 0x1FEU | (1U << 30) | (1U << 31);

static_assert(HES_TOUCH_DMA_BYTES >= HES_TOUCH_WIRE_MAX, "a whole frame must fit one window");
static_assert(HES_TOUCH_IOVA_TX + HES_TOUCH_DMA_BYTES < HES_TOUCH_IOVA_RX, "guard pages between the windows");
static_assert(HES_TOUCH_DMA_BYTES <= kAllocBytes && HES_TOUCH_TABLE_PAGES * kPage <= kAllocBytes,
              "allocation size");

struct Pages {
	IOBufferMemoryDescriptor *desc;
	uint8_t *va;
	uint64_t pa[HES_TOUCH_DMA_PAGES];
};

struct DmaState {
	const char *phase = "off";
	volatile uint8_t *engine = nullptr;
	volatile uint8_t *wrapper = nullptr;
	IOMemoryMap *smmuMap = nullptr;
	volatile uint8_t *smmu = nullptr;
	volatile uint8_t *cb = nullptr;
	Pages tables = {}, tx = {}, rx = {};
	struct hes_touch_smmu_plan plan = {};
	uint32_t oldS2cr = 0U;
	uint32_t smr = 0U;
	uint32_t ttbr0 = 0U;
	bool routed = false;
	bool ready = false;
	bool drained = true; /* no outstanding transfer before the first start */
	volatile bool halted = false;
	struct geni_spi spi = {};
	struct hes_touch_clock clock = {};
	uint64_t sleepUntil = 0ULL;
	uint32_t sleepEvent = 0U;
	unsigned faultStreak = 0U;
	uint32_t transfers = 0U;
	uint32_t recovered = 0U;
	uint32_t lastFsr = 0U;
	uint32_t lastFar = 0U;
	int lastRc = 0;
	uint32_t lastWanted = 0U;
	uint32_t lastMoved = 0U;
	unsigned settlePolls = 0U;
	uint32_t lastEngineStatus = 0U;
	uint32_t lastTxReset = 0U;
	uint32_t lastRxReset = 0U;
};

DmaState gDma;
struct hes_touch_smmu_census gCensus; /* 1.5 KiB: too large for a kernel stack */

inline uint32_t
rd(volatile uint8_t *base, uint32_t off)
{
	uint32_t v;
#if defined(__aarch64__)
	const auto *p = base + off;
	__asm__ volatile("ldr %w0, [%1]" : "=r"(v) : "r"(p) : "memory");
	__asm__ volatile("dsb ld" ::: "memory");
#else
	v = *reinterpret_cast<volatile uint32_t *>(base + off);
#endif
	return v;
}

inline void
wr(volatile uint8_t *base, uint32_t off, uint32_t v)
{
#if defined(__aarch64__)
	auto *p = base + off;
	__asm__ volatile("dsb sy" ::: "memory");
	__asm__ volatile("str %w0, [%1]" :: "r"(v), "r"(p) : "memory");
	__asm__ volatile("dsb sy" ::: "memory");
#else
	*reinterpret_cast<volatile uint32_t *>(base + off) = v;
#endif
}

void
cacheCleanInval(void *, void *virt, size_t len)
{
	const uintptr_t end = reinterpret_cast<uintptr_t>(virt) + len;
	for (uintptr_t line = reinterpret_cast<uintptr_t>(virt) & ~63ULL; line < end; line += 64U) {
		__asm__ volatile("dc civac, %0" :: "r"(line) : "memory");
	}
	__asm__ volatile("dsb sy" ::: "memory");
}

/* ---- GeniSpi callbacks ---- */
uint32_t engineRd(void *, uint32_t reg)              { return rd(gDma.engine, reg); }
void     engineWr(void *, uint32_t reg, uint32_t v)  { wr(gDma.engine, reg, v); }
uint32_t wrapperRd(void *, uint32_t reg)             { return rd(gDma.wrapper, reg); }
void     wrapperWr(void *, uint32_t reg, uint32_t v) { wr(gDma.wrapper, reg, v); }

/* A full frame takes milliseconds on the wire. Sleep through most of it once,
 * then poll the end. */
void
engineDelay(void *, unsigned us)
{
	const uint64_t until = gDma.sleepUntil;
	gDma.sleepUntil = 0ULL;
	if (until != 0ULL && mach_absolute_time() < until) {
		if (assert_wait_deadline_with_leeway(reinterpret_cast<event_t>(&gDma.sleepEvent), THREAD_UNINT,
		                                     TIMEOUT_URGENCY_SYS_CRITICAL, until,
		                                     TIMEOUT_NO_LEEWAY) == THREAD_WAITING) {
			thread_block(THREAD_CONTINUE_NULL);
		}
		return;
	}
	IODelay(us != 0U ? us : 1U);
}

/* ---- Memory ---- */
bool
allocPages(Pages &p)
{
	if (p.va) {
		return true;
	}
	p.desc = IOBufferMemoryDescriptor::inTaskWithPhysicalMask(
	    kernel_task,
	    static_cast<IOOptionBits>(kIOMemoryPhysicallyContiguous) | static_cast<IOOptionBits>(kIODirectionInOut),
	    kAllocBytes, kPhysicalMask);
	if (!p.desc) {
		return false;
	}
	if (p.desc->prepare(kIODirectionInOut) != kIOReturnSuccess) {
		OSSafeReleaseNULL(p.desc);
		return false;
	}
	for (unsigned i = 0U; i < HES_TOUCH_DMA_PAGES; ++i) {
		IOByteCount len = 0;
		p.pa[i] = p.desc->getPhysicalSegment(i * kPage, &len, kIOMemoryMapperNone);
		if (!p.pa[i] || len < kPage) {
			p.desc->complete(kIODirectionInOut);
			OSSafeReleaseNULL(p.desc);
			return false;
		}
	}
	p.va = static_cast<uint8_t *>(p.desc->getBytesNoCopy());
	memset(p.va, 0, kAllocBytes);
	cacheCleanInval(nullptr, p.va, kAllocBytes);
	return true;
}

/* ---- SMMU ---- */
bool
tlbInvalidate()
{
	wr(gDma.cb, kCbTlbiAsid, HES_TOUCH_SMMU_ASID);
	wr(gDma.cb, kCbTlbSync, 1U);
	for (unsigned i = 0U; i < 1000U; ++i) {
		if ((rd(gDma.cb, kCbTlbStatus) & 1U) == 0U) {
			return true;
		}
		IODelay(10);
	}
	return false;
}

/* The bank and the stream entry still hold what we programmed. */
bool
contextOurs()
{
	const uint32_t s2cr = rd(gDma.smmu, s2crReg(gDma.plan.stream));
	return gDma.routed &&
	       rd(gDma.smmu, smrReg(gDma.plan.stream)) == gDma.smr &&
	       ((s2cr >> 16) & 3U) == 0U && (s2cr & 0xFFU) == gDma.plan.bank &&
	       (rd(gDma.cb, kCbSctlr) & 1U) != 0U &&
	       rd(gDma.cb, kCbTtbr0Lo) == gDma.ttbr0;
}

bool
contextHealthy()
{
	const uint32_t fsr = rd(gDma.cb, kCbFsr);
	if ((fsr & kFsrFault) != 0U) {
		gDma.lastFsr = fsr;
		gDma.lastFar = rd(gDma.cb, kCbFarLo);
		return false;
	}
	return contextOurs();
}

bool
unrouteStreamLocked()
{
	if (gDma.routed) {
		if (gDma.plan.reuse_stream) {
			wr(gDma.smmu, s2crReg(gDma.plan.stream), gDma.oldS2cr);
		} else {
			wr(gDma.smmu, smrReg(gDma.plan.stream), 0U);
			wr(gDma.smmu, s2crReg(gDma.plan.stream), gDma.oldS2cr);
		}
	}
	wr(gDma.cb, kCbSctlr, 0U);
	const bool synced = tlbInvalidate();
	const bool removed = synced && rd(gDma.cb, kCbSctlr) == 0U &&
	    rd(gDma.smmu, smrReg(gDma.plan.stream)) == gCensus.smr[gDma.plan.stream] &&
	    rd(gDma.smmu, s2crReg(gDma.plan.stream)) == gDma.oldS2cr;
	if (removed) gDma.routed = false;
	return removed;
}

bool
unrouteStream()
{
	HesAppsSmmuGuard owner;
	// Recheck after acquiring the table lock; the caller's prior observation
	// cannot authorize overwriting a route that changed while waiting.
	if (!owner)
		return false;
	if (!contextOurs() || !unrouteStreamLocked() || !owner.retire(HesAppsSmmuClient::Touch)) {
		(void)owner.quarantine(HesAppsSmmuClient::Touch);
		return false;
	}
	return true;
}

int
smmuStart()
{
	HesAppsSmmuGuard owner;
	if (!owner)
		return -EBUSY;
	HesAppsSmmuClaimState existing;
	if (!owner.state(HesAppsSmmuClient::Touch, &existing) || existing != HesAppsSmmuClaimState::Free)
		return -EBUSY;
	if (!gDma.smmu) {
		IODeviceMemory *mem = IODeviceMemory::withRange(HES_TOUCH_SMMU_PA, HES_TOUCH_SMMU_SIZE);
		gDma.smmuMap = mem ? mem->map(kIOMapAnywhere | kIOMapInhibitCache) : nullptr;
		OSSafeReleaseNULL(mem);
		if (!gDma.smmuMap) {
			return -ENOMEM;
		}
		gDma.smmu = reinterpret_cast<volatile uint8_t *>(gDma.smmuMap->getVirtualAddress());
	}
	volatile uint8_t *s = gDma.smmu;

	gCensus.cr0 = rd(s, 0x00U);
	gCensus.id0 = rd(s, 0x20U);
	gCensus.id1 = rd(s, 0x24U);
	gCensus.id2 = rd(s, 0x28U);
	struct hes_touch_smmu_geometry geo = {};
	hes_apps_smmu_resources held{};
	if (!owner.snapshot(&held)) return -EBUSY;
	enum hes_touch_smmu_refusal refusal =
	    hes_touch_smmu_geometry(gCensus.cr0, gCensus.id0, gCensus.id1, gCensus.id2, &geo);
	if (refusal == HES_TOUCH_SMMU_OK) {
		for (uint32_t i = 0U; i < geo.streams; ++i) {
			gCensus.smr[i]  = rd(s, smrReg(i));
			gCensus.s2cr[i] = rd(s, s2crReg(i));
		}
		for (uint32_t b = 0U; b < geo.banks; ++b) {
			gCensus.sctlr[b] = rd(s, (geo.global_pages + b) * kPage + kCbSctlr);
		}
		refusal = hes_touch_smmu_plan_excluding(&gCensus, HES_TOUCH_SMMU_SID, &held, &gDma.plan);
	}
	if (refusal != HES_TOUCH_SMMU_OK) {
		printf("HES TOUCH: SMMU refused (%d) cr0=%08x id=%08x/%08x/%08x\n", static_cast<int>(refusal),
		       gCensus.cr0, gCensus.id0, gCensus.id1, gCensus.id2);
		return -EBUSY;
	}

	const uint32_t bank = gDma.plan.bank;
	const uint32_t stream = gDma.plan.stream;
	uint64_t *tables[HES_TOUCH_TABLE_PAGES];
	for (unsigned i = 0U; i < HES_TOUCH_TABLE_PAGES; ++i) {
		tables[i] = reinterpret_cast<uint64_t *>(gDma.tables.va + i * kPage);
	}
	if (!hes_touch_smmu_build_tables(tables, gDma.tables.pa, gDma.tx.pa, gDma.rx.pa)) {
		return -EINVAL;
	}
	cacheCleanInval(nullptr, gDma.tables.va, kAllocBytes);

	/* The census is only a snapshot: check our two choices again right before
	 * the first write. */
	gDma.cb = s + static_cast<size_t>(geo.global_pages + bank) * kPage;
	gDma.oldS2cr = rd(s, s2crReg(stream));
	if (rd(gDma.cb, kCbSctlr) != gCensus.sctlr[bank] ||
	    rd(s, smrReg(stream)) != gCensus.smr[stream] || gDma.oldS2cr != gCensus.s2cr[stream]) {
		return -EBUSY;
	}

	hes_apps_smmu_resources claim{};
	claim.streams[stream / 64] = UINT64_C(1) << (stream % 64);
	claim.banks[bank / 64] = UINT64_C(1) << (bank % 64);
	claim.asids[HES_TOUCH_SMMU_ASID / 64] = UINT64_C(1) << (HES_TOUCH_SMMU_ASID % 64);
	if (!owner.claim(HesAppsSmmuClient::Touch, claim)) return -EBUSY;
	if (!owner.begin(HesAppsSmmuClient::Touch)) {
		(void)owner.cancel(HesAppsSmmuClient::Touch); return -EBUSY;
	}
	/* Program the bank completely before any stream can reach it. */
	gDma.ttbr0 = static_cast<uint32_t>(gDma.tables.pa[0]);
	wr(gDma.cb, kCbSctlr, 0U);
	wr(s, cba2rReg(bank), kCba2rVa64);
	wr(s, cbarReg(bank), kCbarStage1);
	wr(gDma.cb, kCbTcr2, kTcr2);
	wr(gDma.cb, kCbTcr, kTcr);
	wr(gDma.cb, kCbTtbr0Lo, gDma.ttbr0);
	wr(gDma.cb, kCbTtbr0Hi, static_cast<uint32_t>(gDma.tables.pa[0] >> 32) | (HES_TOUCH_SMMU_ASID << 16));
	wr(gDma.cb, kCbTtbr1Lo, 0U);
	wr(gDma.cb, kCbTtbr1Hi, 0U);
	wr(gDma.cb, kCbMair0, kMair0);
	wr(gDma.cb, kCbMair1, 0U);
	const bool synced = tlbInvalidate();
	wr(gDma.cb, kCbFsr, rd(gDma.cb, kCbFsr));
	if (synced) wr(gDma.cb, kCbSctlr, kSctlrOn);
	if (!synced || rd(gDma.cb, kCbSctlr) != kSctlrOn ||
	    rd(gDma.cb, kCbTtbr0Lo) != gDma.ttbr0 ||
	    rd(gDma.cb, kCbTtbr0Hi) != (static_cast<uint32_t>(gDma.tables.pa[0] >> 32) | (HES_TOUCH_SMMU_ASID << 16)) ||
	    rd(gDma.cb, kCbTtbr1Lo) != 0U || rd(gDma.cb, kCbTtbr1Hi) != 0U ||
	    rd(gDma.cb, kCbTcr) != kTcr || rd(gDma.cb, kCbTcr2) != kTcr2 ||
	    rd(gDma.cb, kCbMair0) != kMair0 || rd(gDma.cb, kCbMair1) != 0U ||
	    rd(s, cba2rReg(bank)) != kCba2rVa64 || rd(s, cbarReg(bank)) != kCbarStage1) {
		printf("HES TOUCH: SMMU bank %u readback failed (sync=%d)\n", bank, synced ? 1 : 0);
		if (!unrouteStreamLocked() || !owner.retire(HesAppsSmmuClient::Touch))
			(void)owner.quarantine(HesAppsSmmuClient::Touch);
		return -EIO;
	}

	gDma.routed = true;
	wr(s, s2crReg(stream), bank);
	if (!gDma.plan.reuse_stream) {
		wr(s, smrReg(stream), 0x80000000U | HES_TOUCH_SMMU_SID);
	}
	gDma.smr = rd(s, smrReg(stream));
	if (gDma.smr != (0x80000000U | HES_TOUCH_SMMU_SID) ||
	    rd(s, s2crReg(stream)) != bank || !contextHealthy()) {
		printf("HES TOUCH: SMMU stream %u readback failed (smr=%08x fsr=%08x)\n", stream, gDma.smr, gDma.lastFsr);
		if (!unrouteStreamLocked() || !owner.retire(HesAppsSmmuClient::Touch))
			(void)owner.quarantine(HesAppsSmmuClient::Touch);
		return -EIO;
	}
	if (!owner.activate(HesAppsSmmuClient::Touch)) {
		(void)owner.quarantine(HesAppsSmmuClient::Touch); return -EIO;
	}
	return 0;
}

bool
engineIdle()
{
	return (rd(gDma.engine, SE_GENI_STATUS) & GENI_STATUS_M_ACTIVE) == 0U;
}

/* DONE and master-idle are separate observations. After a known upstream
 * error, idle alone also says nothing about the two DMA resets it issued.
 * Status bits remain latched here: no GIC handler clears them, and the pinned
 * transfer clears stale TX/RX status before every new command. */
bool
settleTransfer(int rc)
{
	gDma.settlePolls = 0U;
	gDma.lastEngineStatus = 0U;
	gDma.lastTxReset = 0U;
	gDma.lastRxReset = 0U;
	if (rc != 0 && rc != GENI_ERR_TIMEOUT && rc != GENI_ERR_IO) {
		return false; /* an unknown path provides no DMA completion proof */
	}
	for (;;) {
		gDma.lastEngineStatus = rd(gDma.engine, SE_GENI_STATUS);
		if (rc != 0) {
			gDma.lastTxReset = rd(gDma.engine, SE_DMA_TX_IRQ_STAT);
			gDma.lastRxReset = rd(gDma.engine, SE_DMA_RX_IRQ_STAT);
		}
		const bool resetsDone = rc == 0 ||
		    ((gDma.lastTxReset & gDma.lastRxReset & GENI_DMA_RESET_DONE) != 0U);
		if ((gDma.lastEngineStatus & GENI_STATUS_M_ACTIVE) == 0U && resetsDone) {
			gDma.drained = true;
			return true;
		}
		if (gDma.settlePolls == kSettlePolls) {
			return false;
		}
		IODelay(1);
		++gDma.settlePolls;
	}
}

void
planSleep(unsigned bytes)
{
	gDma.sleepUntil = 0ULL;
	if (gDma.clock.actual_hz == 0U) {
		return;
	}
	const uint64_t us = static_cast<uint64_t>(bytes) * 8ULL * 1000000ULL / gDma.clock.actual_hz;
	if (us >= 400ULL) {
		uint64_t ticks = 0ULL;
		nanoseconds_to_absolutetime((us - 100ULL) * 1000ULL, &ticks);
		gDma.sleepUntil = mach_absolute_time() + ticks;
	}
}

/* Runs the bytes already in the TX window; the reply lands in the RX window. */
int
transfer(unsigned bytes)
{
	if (!gDma.ready || gDma.halted) {
		return -ENXIO;
	}
	if (bytes == 0U || bytes > HES_TOUCH_DMA_BYTES) {
		return -EINVAL;
	}
	if (!contextHealthy()) {
		gDma.halted = true;
		gDma.phase = "context-lost";
		return -ENXIO;
	}
	/* SET preserves the driver's other status enables; its GIC line remains
	 * disabled. Arm reset completion before any error recovery can start. */
	wr(gDma.engine, SE_DMA_TX_IRQ_EN_SET, GENI_DMA_RESET_DONE);
	wr(gDma.engine, SE_DMA_RX_IRQ_EN_SET, GENI_DMA_RESET_DONE);
	gDma.drained = false;
	planSleep(bytes);
	const int rc = geni_spi_transfer(&gDma.spi, gDma.tx.va, gDma.rx.va, bytes, 0);
	gDma.sleepUntil = 0ULL;
	gDma.transfers++;

	struct hes_touch_dma_result r = {};
	r.status = rc == 0 ? HES_TOUCH_DMA_STATUS_OK
	         : rc == GENI_ERR_TIMEOUT ? HES_TOUCH_DMA_STATUS_TIMEOUT : HES_TOUCH_DMA_STATUS_BUS_ERROR;
	r.wanted = bytes;
	r.moved = gDma.spi.last_rx_in;
	r.engine_idle = settleTransfer(rc); /* includes DMA completion/reset proof */
	r.context_ok = contextHealthy();
	gDma.lastRc = rc;
	gDma.lastWanted = r.wanted;
	gDma.lastMoved = r.moved;
	switch (hes_touch_dma_judge(&r, &gDma.faultStreak)) {
	case HES_TOUCH_DMA_GOOD:
		return 0;
	case HES_TOUCH_DMA_RECOVER:
		gDma.recovered++;
		return -EAGAIN;
	case HES_TOUCH_DMA_HALT:
		break;
	}
	/* The buffers and tables stay allocated for good: an engine that will not
	 * stop can then only write into its own window. */
	gDma.halted = true;
	gDma.phase = "halted";
	printf("HES TOUCH: DMA halted rc=%d moved=%u/%u idle=%d ctx=%d fsr=%08x far=%08x m_irq=%08x "
	       "drain=%u wait=%u se=%08x reset=%08x/%08x\n",
	       rc, r.moved, r.wanted, r.engine_idle ? 1 : 0, r.context_ok ? 1 : 0,
	       gDma.lastFsr, gDma.lastFar, gDma.spi.snap_irq, gDma.drained ? 1U : 0U,
	       gDma.settlePolls, gDma.lastEngineStatus, gDma.lastTxReset, gDma.lastRxReset);
	return -ENXIO;
}

int
engineStart(const uint32_t *rates)
{
	struct geni_spi &spi = gDma.spi;
	memset(&spi, 0, sizeof(spi));
	spi.se.rd            = engineRd;
	spi.se.wr            = engineWr;
	spi.se.delay_us      = engineDelay;
	spi.wrapper.rd       = wrapperRd;
	spi.wrapper.wr       = wrapperWr;
	spi.wrapper.delay_us = engineDelay;
	spi.poll_only        = 2; /* keep the engine's status latching; its GIC line stays disabled */
	spi.poll_limit       = kPollLimit;
	spi.use_dma          = 1;
	spi.dma.clean        = cacheCleanInval;
	spi.dma.clean_inval  = cacheCleanInval;
	spi.dma.inval        = cacheCleanInval;
	spi.dma.tx_virt      = gDma.tx.va;
	spi.dma.rx_virt      = gDma.rx.va;
	spi.dma.tx_phys      = HES_TOUCH_IOVA_TX;
	spi.dma.rx_phys      = HES_TOUCH_IOVA_RX;
	spi.dma.size         = HES_TOUCH_DMA_BYTES;

	int rc = geni_spi_init(&spi);
	if (rc == 0) {
		rc = geni_spi_setup(&spi, 0U, 0U); /* mode 0, CS0 */
	}
	if (rc != 0) {
		printf("HES TOUCH: GENI init rc=%d proto=%u fw=%08x if_dis=%x hw=%08x\n", rc,
		       spi.info.protocol, spi.info.fw_revision, spi.info.if_disable, spi.info.hw_param0);
		return rc;
	}
	wr(gDma.engine, kSpiDelayReg, 0U);
	if (!hes_touch_pick_clock(rates, spi.oversampling, HES_TOUCH_SPI_MAX_HZ, &gDma.clock)) {
		return -ERANGE;
	}
	/* Ask for the ceiling, not for the rounded-down result: the driver derives
	 * the same divider as hes_touch_pick_clock() from it. */
	return geni_spi_set_clock(&spi, HES_TOUCH_SPI_MAX_HZ, gDma.clock.source_hz, gDma.clock.level);
}

} // namespace

extern "C" int
hes_touch_dma_start(const struct hes_touch_dma_config *config)
{
	if (!config || !config->engine || !config->wrapper || !config->dfs_rates) {
		return -EINVAL;
	}
	if (gDma.ready || gDma.halted) {
		return gDma.halted ? -ENXIO : 0;
	}
	gDma.engine = config->engine;
	gDma.wrapper = config->wrapper;
	if (!engineIdle()) {
		gDma.phase = "engine-busy"; /* never move a stream under a running engine */
		return -EBUSY;
	}
	if (!allocPages(gDma.tables) || !allocPages(gDma.tx) || !allocPages(gDma.rx)) {
		gDma.phase = "no-memory";
		return -ENOMEM;
	}
	int rc = smmuStart();
	if (rc != 0) {
		gDma.phase = "smmu";
		return rc;
	}
	rc = engineStart(config->dfs_rates);
	if (rc != 0) {
		gDma.phase = "engine";
		if (engineIdle()) {
			if (!unrouteStream())
				gDma.halted = true;
		}
		return rc;
	}
	gDma.ready = true;
	gDma.phase = "on";
	printf("HES TOUCH: SE-DMA bank=%u smr=%u%s clk=%u:%u->%uHz\n", gDma.plan.bank, gDma.plan.stream,
	       gDma.plan.reuse_stream ? "(reused)" : "", gDma.clock.level, gDma.clock.source_hz, gDma.clock.actual_hz);
	return 0;
}

extern "C" int
hes_touch_dma_read(uint32_t address, unsigned bytes, const uint8_t **payload)
{
	if (!payload || !gDma.ready) {
		return -EINVAL;
	}
	if (gDma.halted) {
		return -ENXIO; /* do not modify a window that DMA may still own */
	}
	const unsigned wire = hes_touch_build_read(gDma.tx.va, HES_TOUCH_DMA_BYTES, address, bytes);
	if (wire == 0U) {
		return -EINVAL;
	}
	const int rc = transfer(wire);
	if (rc == 0) {
		*payload = gDma.rx.va + HES_TOUCH_READ_OVERHEAD;
	}
	return rc;
}

extern "C" int
hes_touch_dma_write(uint32_t address, const uint8_t mailbox[HES_TOUCH_MAILBOX_BYTES])
{
	if (!mailbox || !gDma.ready) {
		return -EINVAL;
	}
	if (gDma.halted) {
		return -ENXIO;
	}
	const unsigned wire = hes_touch_build_write(gDma.tx.va, HES_TOUCH_DMA_BYTES, address, mailbox);
	return wire == 0U ? -EINVAL : transfer(wire);
}

extern "C" bool
hes_touch_dma_halted(void)
{
	return gDma.halted;
}

extern "C" void
hes_touch_dma_stop(void)
{
	if (!gDma.ready) {
		return;
	}
	gDma.ready = false;
	/* Give the context back only when nothing can still be using it. */
	if (gDma.drained && engineIdle() && contextOurs()) {
		if (!unrouteStream()) {
			gDma.halted = true;
			gDma.phase = "smmu-owner";
			return;
		}
		if (!gDma.halted) {
			gDma.phase = "off";
		}
	}
}

extern "C" size_t
hes_touch_dma_format(char *buf, size_t cap)
{
	if (!buf || cap == 0U) {
		return 0U;
	}
	const int n = snprintf(buf, cap,
	    "dma=%s cb=%u smr=%u clk=%u->%uHz xfer=%u recov=%u last=%d:%u/%u fsr=%x far=%x "
	    "drain=%u wait=%u se=%x reset=%x/%x",
	    gDma.phase, gDma.plan.bank, gDma.plan.stream, gDma.clock.source_hz, gDma.clock.actual_hz,
	    gDma.transfers, gDma.recovered, gDma.lastRc, gDma.lastMoved, gDma.lastWanted,
	    gDma.lastFsr, gDma.lastFar, gDma.drained ? 1U : 0U, gDma.settlePolls,
	    gDma.lastEngineStatus, gDma.lastTxReset, gDma.lastRxReset);
	return n <= 0 ? 0U : (static_cast<size_t>(n) < cap ? static_cast<size_t>(n) : cap - 1U);
}
