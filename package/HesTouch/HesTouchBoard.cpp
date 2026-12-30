// SPDX-License-Identifier: BSD-2-Clause-Patent
/*
 * Honor WIN Tablet (HES-W00 / HNHES-Q, SM8850P) touchscreen (THESCI1500)
 * board glue: clocks, pads, rails, reset, interrupt, worker thread and the
 * baldur_touch_* ABI.
 *
 * Boot arguments:
 *   hes-touch         0 off, 1 identify only (default), 2 decode and track, 3 HID input
 *   hes-touch-wake    1 a touch on the dark panel asks macOS to wake (default)
 *   hes-touch-orient  sensor correction, see struct hes_touch_map
 *   tb-land, fb-gpu   desktop rotation, same condition as the display
 *
 * All hardware access happens on one worker thread. It waits for the first
 * display flip, so a mistake here can not cost the boot console. The ISR only
 * acknowledges GPIO158 and wakes the worker. INTID 240 is the summary line of
 * the whole TLMM and is never masked here.
 */
#if !defined(XNU_HES_DPU_DISPLAY) || !XNU_HES_DPU_DISPLAY
#error "XNU_HES_TOUCH requires XNU_HES_DPU_DISPLAY"
#endif

#include <IOKit/IODeviceMemory.h>
#include <IOKit/IOLib.h>
#include <kern/clock.h>
#include <kern/sched_prim.h>
#include <kern/thread.h>
#include <mach/mach_time.h>
#include <pexpert/pexpert.h>
#include <stdint.h>
#include <string.h>
#include <sys/errno.h>

#include "HesQcomRpmh.h"
#include "HesTouchProto.h"
#include "HesTouchTrack.h"

extern "C" {
IOReturn armcpu_spi_attach(uint32_t intid, bool edge, void (*handler)(void *), void *context,
                           uint32_t *readback, uint64_t *router) __attribute__((weak_import));
IOReturn armcpu_spi_share(uint32_t intid, void (*handler)(void *), void *context) __attribute__((weak_import));

bool   hes_display_first_flip_seen(void); /* GopDisplaySupport.cpp */
bool   hes_panel_dark_get(void);          /* HesDcsBacklight.cpp */

void   baldur_touch_start(void);
size_t baldur_touch_format_status(char *buf, size_t cap);
int    baldur_touch_get_sense_mode(void);
int    baldur_touch_set_sense_mode(int mode);
}

namespace {

/* The logical VM page is 16 KiB on this kernel (VM16K); several of these
 * windows start inside one. */
constexpr uint64_t kPageMask = 0x3FFFULL;

/* ---- Clock controller ---- */
constexpr uint32_t kVoteReg      = 0x8U;
constexpr uint32_t kVoteBits     = (15U << 18) | (1U << 24);
constexpr uint32_t kHaltRegs[]   = { 0x140U, 0x144U, 0x148U, 0x15CU };
constexpr uint32_t kRcgRootOff   = 0x27CU;
constexpr uint32_t kClockOff     = 1U << 31;
constexpr uint32_t kDfsBase      = 0x28CU; /* + 4 * level; the three fields follow */
constexpr uint32_t kDfsCfg       = 0x1CU;
constexpr uint32_t kDfsM         = 0x5CU;
constexpr uint32_t kDfsN         = 0x9CU;

/* ---- TLMM pin registers ---- */
constexpr uint32_t kPinCtl       = 0x0U;
constexpr uint32_t kPinIo        = 0x4U;
constexpr uint32_t kPinIntr      = 0x8U;
constexpr uint32_t kPinStatus    = 0xCU;
constexpr uint32_t kPinStride    = 0x1000U;
constexpr uint32_t kPinCfgMask   = 0x3FFU;
constexpr uint32_t kPinSpi       = 0x44U;  /* function 1, 4 mA, no pull */
constexpr uint32_t kPinResetOut  = 0x240U; /* GPIO, output enabled, 4 mA, no pull */
constexpr uint32_t kPinIrqIn     = 0xC0U;  /* GPIO, input, no pull */
constexpr uint32_t kEgpioPresent = 1U << 11;
constexpr uint32_t kEgpioOwn     = 1U << 12;
constexpr uint32_t kIntrMask     = 0xFFU;
constexpr uint32_t kIntrFalling  = 0x7AU;  /* falling edge to the application cores, still disabled */
constexpr uint32_t kIntrEnable   = 1U;
constexpr uint32_t kSummaryIntid = 240U;

/* ---- RPMh ---- */
constexpr uint32_t kTcsBlock     = 0xD00U;
constexpr uint32_t kTcsIrqEnable = 0x0U;
constexpr uint32_t kTcsIdle      = 1U;     /* status bit 0: the TCS is free */
constexpr size_t   kCmdDbBytes   = 0x20000U;

/* ---- Timing ---- */
constexpr uint32_t kPollMs       = 2U;     /* missed-interrupt fallback */
constexpr uint32_t kBackoffMs    = 50U;    /* poll period of a controller that keeps failing */
constexpr uint32_t kBackoffAfter = 16U;
constexpr uint64_t kSilentMs     = 150ULL; /* no new frame for this long: nothing is on the glass */
constexpr unsigned kProbeBytes   = 32U;

struct Window {
	IOMemoryMap *map;
	volatile uint8_t *base;
};

/* The baselines of the matrix bank the controller is not sending right now. */
struct ParkedBank {
	uint32_t mutual[HES_TOUCH_CELLS];
	uint32_t self[HES_TOUCH_SELF_LINES];
	unsigned samples;
	unsigned selfSamples;
	bool     ready;
	bool     selfReady;
};

enum class Read { New, Same, Bad, Bus };

Window gVote, gHalt, gRcg, gSe, gWrapper, gRsc, gCmdDb, gPads, gReset, gIrqPin;

uint32_t gStarted;
uint32_t gIrqPending; /* also the event the worker sleeps on */
uint32_t gIsrCount;
const char *gStage = "off";

/* Boot arguments, fixed before the worker starts. */
uint32_t gLevel = 1U;
uint32_t gWake = 1U;
struct hes_touch_map gMap;

/* Everything below belongs to the worker; status readers only look. */
struct hes_touch_version gVersion;
bool gVersionOk;
bool gAddressesOk;
bool gIrqAttached;
bool gHidActive;
struct hes_touch_tracker gTracker;
struct ParkedBank gParked;
int gMutualBank = -1;
int gSelfBank = -1;
struct hes_touch_gate gGate;
struct hes_touch_contacts gPrev; /* what HID last accepted, in panel coordinates */
bool gCancelPending;
uint8_t gLastHeader[HES_TOUCH_HEADER_BYTES];
bool gHaveHeader;
unsigned gFrameLen; /* 0: ask the header first */
uint32_t gFrames, gIrqFrames, gBadFrames, gBusErrors, gWakes, gPeak;

inline uint32_t
rd(const Window &w, uint32_t off)
{
	const uint32_t v = *reinterpret_cast<volatile uint32_t *>(w.base + off);
	__asm__ volatile("dsb ld" ::: "memory");
	return v;
}

inline void
wr(const Window &w, uint32_t off, uint32_t v)
{
	__asm__ volatile("dsb st" ::: "memory");
	*reinterpret_cast<volatile uint32_t *>(w.base + off) = v;
	__asm__ volatile("dsb sy" ::: "memory");
}

inline void
update(const Window &w, uint32_t off, uint32_t mask, uint32_t v)
{
	wr(w, off, (rd(w, off) & ~mask) | (v & mask));
}

void
setStage(const char *stage)
{
	__atomic_store_n(&gStage, stage, __ATOMIC_RELEASE);
}

uint64_t
nowMs()
{
	uint64_t ns = 0ULL;
	absolutetime_to_nanoseconds(mach_absolute_time(), &ns);
	return ns / 1000000ULL;
}

bool
mapWindow(Window &w, uint64_t pa, uint64_t len)
{
	if (w.base) {
		return true;
	}
	const uint64_t skew = pa & kPageMask;
	const uint64_t size = (skew + len + kPageMask) & ~kPageMask;
	IODeviceMemory *mem = IODeviceMemory::withRange(pa & ~kPageMask, size);
	w.map = mem ? mem->map(kIOMapAnywhere | kIOMapInhibitCache) : nullptr;
	OSSafeReleaseNULL(mem);
	if (!w.map || w.map->getLength() < size) {
		OSSafeReleaseNULL(w.map);
		return false;
	}
	w.base = reinterpret_cast<volatile uint8_t *>(w.map->getVirtualAddress() + skew);
	return true;
}

bool
mapAll()
{
	return mapWindow(gVote, 0x00152000ULL, 0x1000ULL) &&
	       mapWindow(gHalt, 0x00123000ULL, 0x1000ULL) &&
	       mapWindow(gRcg, 0x00118000ULL, 0x1000ULL) &&
	       mapWindow(gSe, 0x00A88000ULL, 0x4000ULL) &&
	       mapWindow(gWrapper, 0x00AC0000ULL, 0x2000ULL) &&
	       mapWindow(gRsc, 0x18920000ULL, 0x10000ULL) &&
	       mapWindow(gCmdDb, 0x81C60000ULL, kCmdDbBytes) &&
	       mapWindow(gPads, 0x0F128000ULL, 0x4000ULL) &&
	       mapWindow(gReset, 0x0F10D000ULL, 0x1000ULL) &&
	       mapWindow(gIrqPin, 0x0F19E000ULL, 0x1000ULL);
}

/* ---- Clocks and pads ---- */
bool
clocksOn()
{
	update(gVote, kVoteReg, kVoteBits, kVoteBits);
	for (unsigned i = 0U; i < 500U; ++i) {
		uint32_t state = rd(gRcg, kRcgRootOff);
		for (uint32_t reg : kHaltRegs) {
			state |= rd(gHalt, reg);
		}
		if ((state & kClockOff) == 0U) {
			return true;
		}
		IODelay(1);
	}
	return false;
}

void
readDfsRates(uint32_t rates[HES_TOUCH_DFS_LEVELS])
{
	for (uint32_t i = 0U; i < HES_TOUCH_DFS_LEVELS; ++i) {
		const uint32_t level = kDfsBase + 4U * i;
		rates[i] = hes_touch_dfs_rate(rd(gRcg, level + kDfsCfg), rd(gRcg, level + kDfsM),
		                              rd(gRcg, level + kDfsN));
	}
}

bool
padsOn()
{
	for (uint32_t i = 0U; i < 4U; ++i) {
		const uint32_t reg = i * kPinStride + kPinCtl;
		const uint32_t old = rd(gPads, reg);
		const uint32_t own = (old & kEgpioPresent) != 0U ? kEgpioOwn : 0U;
		const uint32_t want = (old & ~kPinCfgMask) | kPinSpi | own;
		wr(gPads, reg, want);
		const uint32_t got = rd(gPads, reg);
		if (((got ^ want) & (kPinCfgMask | own)) != 0U) {
			printf("HES TOUCH: GPIO%u pad %08x, wanted %08x\n", 40U + i, got, want);
			return false;
		}
	}
	return true;
}

/* ---- Rails and reset ---- */
bool
setReset(bool high)
{
	/* Load the output latch before the pin starts driving. */
	update(gReset, kPinIo, 2U, high ? 2U : 0U);
	if (!high) {
		update(gReset, kPinCtl, kPinCfgMask, kPinResetOut);
	}
	return (rd(gReset, kPinCtl) & kPinCfgMask) == kPinResetOut &&
	       ((rd(gReset, kPinIo) & 2U) != 0U) == high;
}

/* One active-only request in TCS0 of DRV2. A TCS that is busy, still set up or
 * has an unhandled completion belongs to somebody else. */
bool
voteRail(const char *name, uint32_t address, uint32_t millivolts)
{
	const struct hes_rsc_layout l = hes_rpmh_rsc_layout(rd(gRsc, 0U));
	const uint32_t status = rd(gRsc, kTcsBlock + l.status);
	const uint32_t enabled = rd(gRsc, kTcsBlock + l.cmd_enable);
	const uint32_t irq = rd(gRsc, kTcsBlock + l.irq_status);
	if ((status & kTcsIdle) == 0U || enabled != 0U || (irq & 1U) != 0U) {
		printf("HES TOUCH: %s: TCS0 in use (status=%x cmds=%x irq=%x)\n", name, status, enabled, irq);
		return false;
	}

	/* Enable last, so the regulator comes up at its voltage in high-power mode. */
	const uint32_t addresses[] = { address + HES_RPMH_VRM_VOLTAGE, address + HES_RPMH_VRM_MODE,
	                               address + HES_RPMH_VRM_ENABLE };
	const uint32_t values[] = { millivolts, HES_RPMH_VRM_MODE_HPM, 1U };
	struct hes_rpmh_write writes[HES_RPMH_MAX_WRITES];
	unsigned n = hes_rpmh_active_request(&l, 0U, addresses, values, 3U, writes, HES_RPMH_MAX_WRITES);
	if (n == 0U) {
		return false;
	}
	const uint32_t irqEnable = rd(gRsc, kTcsBlock + kTcsIrqEnable);
	wr(gRsc, kTcsBlock + kTcsIrqEnable, irqEnable | 1U);
	for (unsigned i = 0U; i < n; ++i) {
		wr(gRsc, kTcsBlock + writes[i].offset, writes[i].value);
	}
	bool done = false;
	for (unsigned i = 0U; i < 2000U && !done; ++i) {
		done = (rd(gRsc, kTcsBlock + l.irq_status) & 1U) != 0U;
		if (!done) {
			IODelay(1);
		}
	}
	if (done) {
		n = hes_rpmh_finish(&l, 0U, writes, HES_RPMH_MAX_WRITES);
		for (unsigned i = 0U; i < n; ++i) {
			wr(gRsc, kTcsBlock + writes[i].offset, writes[i].value);
		}
		wr(gRsc, kTcsBlock + l.wait_for_cmpl, 0U);
	} else {
		/* Leave the request alone: the RSC may still be sending it. */
		printf("HES TOUCH: %s: RPMh request timed out\n", name);
	}
	wr(gRsc, kTcsBlock + kTcsIrqEnable, irqEnable);
	return done;
}

bool
findRails(uint32_t *io, uint32_t *vcc)
{
	uint32_t *copy = static_cast<uint32_t *>(IOMalloc(kCmdDbBytes));
	if (!copy) {
		return false;
	}
	for (uint32_t i = 0U; i < kCmdDbBytes / 4U; ++i) {
		copy[i] = rd(gCmdDb, 4U * i);
	}
	/* Names are matched byte for byte; cmd-db spells the regulators in capitals. */
	const uint8_t *db = reinterpret_cast<const uint8_t *>(copy);
	struct hes_rpmh_resource l4 = {}, l14 = {};
	const int rc4 = hes_rpmh_cmd_db_find(db, kCmdDbBytes, "L4B_E0", &l4);
	const int rc14 = hes_rpmh_cmd_db_find(db, kCmdDbBytes, "L14B_E0", &l14);
	IOFree(copy, kCmdDbBytes);
	if (rc4 != HES_RPMH_OK || rc14 != HES_RPMH_OK || l4.address == l14.address ||
	    ((l4.address | l14.address) & 3U) != 0U ||
	    HES_RPMH_SLAVE(l4.address) != HES_RPMH_SLAVE_VRM ||
	    HES_RPMH_SLAVE(l14.address) != HES_RPMH_SLAVE_VRM) {
		printf("HES TOUCH: cmd-db L4B_E0 rc=%d %x, L14B_E0 rc=%d %x\n", rc4, l4.address, rc14, l14.address);
		return false;
	}
	*io = l4.address;
	*vcc = l14.address;
	return true;
}

bool
powerOn()
{
	uint32_t io = 0U, vcc = 0U;
	if (!findRails(&io, &vcc)) {
		return false;
	}
	if (!setReset(false) || !voteRail("L4B_E0", io, 1800U)) {
		return false;
	}
	IOSleep(7);
	if (!voteRail("L14B_E0", vcc, 3200U)) {
		return false;
	}
	IOSleep(12);
	if (!setReset(true)) {
		return false;
	}
	IOSleep(200);
	return true;
}

/* ---- Interrupt ---- */
void
touchIsr(void *)
{
	/* The summary line is shared: other pins raise it too. */
	if ((rd(gIrqPin, kPinStatus) & 1U) == 0U) {
		return;
	}
	wr(gIrqPin, kPinStatus, 0U);
	__atomic_fetch_add(&gIsrCount, 1U, __ATOMIC_RELAXED);
	__atomic_store_n(&gIrqPending, 1U, __ATOMIC_RELEASE);
	thread_wakeup(reinterpret_cast<event_t>(&gIrqPending));
}

void
irqOn()
{
	update(gIrqPin, kPinCtl, kPinCfgMask, kPinIrqIn);
	update(gIrqPin, kPinIntr, kIntrMask, kIntrFalling);
	wr(gIrqPin, kPinStatus, 0U);
	IOReturn rc = kIOReturnUnsupported;
	if (armcpu_spi_attach) {
		rc = armcpu_spi_attach(kSummaryIntid, false, &touchIsr, nullptr, nullptr, nullptr);
		if (rc == kIOReturnExclusiveAccess && armcpu_spi_share) {
			/* Another TLMM user came first; join its level-triggered line. */
			rc = armcpu_spi_share(kSummaryIntid, &touchIsr, nullptr);
		}
	}
	gIrqAttached = rc == kIOReturnSuccess;
	if (gIrqAttached) {
		update(gIrqPin, kPinIntr, kIntrEnable, kIntrEnable);
	}
	printf("HES TOUCH: GPIO158 %s (rc=0x%x)\n", gIrqAttached ? "interrupt on" : "polled", (unsigned)rc);
}

/* Only our own pin. The handler stays registered and finds nothing to do. */
void
irqOff()
{
	if (gIrqAttached) {
		update(gIrqPin, kPinIntr, kIntrEnable, 0U);
		wr(gIrqPin, kPinStatus, 0U);
	}
}

/* Returns true when GPIO158 fired, false on the fallback timeout. */
bool
waitForFrame(uint32_t timeoutMs)
{
	uint64_t deadline = 0ULL;
	clock_interval_to_deadline(timeoutMs, kMillisecondScale, &deadline);
	if (assert_wait_deadline_with_leeway(reinterpret_cast<event_t>(&gIrqPending), THREAD_UNINT,
	                                     TIMEOUT_URGENCY_SYS_CRITICAL, deadline,
	                                     TIMEOUT_NO_LEEWAY) == THREAD_WAITING) {
		/* An interrupt between the last read and the assert must not be lost. */
		if (__atomic_load_n(&gIrqPending, __ATOMIC_ACQUIRE) != 0U) {
			(void)clear_wait(current_thread(), THREAD_AWAKENED);
		}
		thread_block(THREAD_CONTINUE_NULL);
	}
	bool fired = __atomic_exchange_n(&gIrqPending, 0U, __ATOMIC_ACQ_REL) != 0U;
	/* The pin can latch an edge that never reached us through INTID 240. */
	if ((rd(gIrqPin, kPinStatus) & 1U) != 0U) {
		wr(gIrqPin, kPinStatus, 0U);
		fired = true;
	}
	return fired;
}

/* ---- Controller ---- */
bool
identify()
{
	enum hes_touch_version_status status = HES_TOUCH_VERSION_BAD_SUM;
	int rc = 0;
	for (unsigned i = 0U; i < 10U && !hes_touch_dma_halted(); ++i) {
		const uint8_t *p = nullptr;
		rc = hes_touch_dma_read(HES_TOUCH_ADDR_VERSION, HES_TOUCH_VERSION_BYTES, &p);
		if (rc == 0) {
			status = hes_touch_parse_version(p, &gVersion);
			if (status == HES_TOUCH_VERSION_OK) {
				gVersionOk = true;
				return true;
			}
		}
		IOSleep(20);
	}
	printf("HES TOUCH: no version record (rc=%d status=%d)\n", rc, static_cast<int>(status));
	return false;
}

/* The info record must name the two registers we are about to use. */
bool
checkInfo()
{
	for (unsigned i = 0U; i < 3U && !hes_touch_dma_halted(); ++i) {
		const uint8_t *p = nullptr;
		if (hes_touch_dma_read(HES_TOUCH_ADDR_INFO, 2U, &p) == 0) {
			const unsigned length = hes_touch_info_length(p, 2U);
			if (length != 0U && hes_touch_dma_read(HES_TOUCH_ADDR_INFO, length, &p) == 0 &&
			    hes_touch_info_valid(p, length)) {
				return hes_touch_info_has_address(p, length, gVersion.frame_address) &&
				       hes_touch_info_has_address(p, length, gVersion.command_address);
			}
		}
		IOSleep(20);
	}
	return false;
}

bool
sendCommand(uint8_t op)
{
	const uint8_t value = hes_touch_op_value(op);
	enum hes_touch_ack ack = HES_TOUCH_ACK_PENDING;
	int rc = 0;
	for (unsigned attempt = 0U; attempt < 5U && !hes_touch_dma_halted(); ++attempt) {
		uint8_t mailbox[HES_TOUCH_MAILBOX_BYTES];
		hes_touch_build_mailbox(mailbox, op, value);
		rc = hes_touch_dma_write(gVersion.command_address, mailbox);
		if (rc != 0) {
			IOSleep(5);
			continue;
		}
		for (unsigned poll = 0U; poll < 5U; ++poll) {
			const uint8_t *reply = nullptr;
			rc = hes_touch_dma_read(gVersion.command_address, HES_TOUCH_MAILBOX_BYTES, &reply);
			if (rc != 0) {
				break;
			}
			ack = hes_touch_check_ack(reply, op, value);
			if (ack == HES_TOUCH_ACK_OK) {
				IOSleep(1);
				return true;
			}
			if (ack == HES_TOUCH_ACK_REFUSED) {
				break; /* or the echo of an older command: send ours again */
			}
			IOSleep(ack == HES_TOUCH_ACK_BUSY ? 10U : 2U);
		}
		IOSleep(5);
	}
	printf("HES TOUCH: command %02x failed (rc=%d ack=%d)\n", op, rc, static_cast<int>(ack));
	return false;
}

bool
startScanning()
{
	/* The prepare step only tunes the scan frequency. Without its ack the
	 * controller still reports, so only the other two are mandatory. */
	(void)sendCommand(HES_TOUCH_OP_PREPARE);
	IOSleep(200);
	if (!sendCommand(HES_TOUCH_OP_SCAN) || !sendCommand(HES_TOUCH_OP_REPORT)) {
		return false;
	}
	IOSleep(10);
	return true;
}

/* ---- Frames ---- */

/* Without an interrupt the only sign of a new scan is a changed header.
 * Feeding one scan to the tracker twice would defeat its confirmation. */
Read
probeHeader()
{
	const uint8_t *p = nullptr;
	if (hes_touch_dma_read(gVersion.frame_address, kProbeBytes, &p) != 0) {
		return Read::Bus;
	}
	struct hes_touch_header header;
	if (!hes_touch_parse_header(p, kProbeBytes, &header)) {
		return Read::Bad;
	}
	if (gHaveHeader && memcmp(gLastHeader, p, sizeof(gLastHeader)) == 0) {
		return Read::Same;
	}
	gFrameLen = header.length;
	return Read::New;
}

/* The views in *frame are valid until the next transfer. */
Read
readFrame(struct hes_touch_frame *frame)
{
	for (unsigned attempt = 0U; attempt < 2U; ++attempt) {
		const unsigned length = gFrameLen;
		const uint8_t *p = nullptr;
		if (hes_touch_dma_read(gVersion.frame_address, length, &p) != 0) {
			return Read::Bus;
		}
		if (hes_touch_parse_frame(p, length, frame)) {
			memcpy(gLastHeader, p, sizeof(gLastHeader));
			gHaveHeader = true;
			/* Already limited to 20..8192 by the parser; frames have even lengths. */
			gFrameLen = (frame->header.next + 1U) & ~1U;
			return Read::New;
		}
		struct hes_touch_header header;
		if (!hes_touch_parse_header(p, length, &header) || header.length <= length) {
			break;
		}
		gFrameLen = header.length; /* longer than announced: read all of it once */
	}
	gFrameLen = 0U;
	return Read::Bad;
}

void
swapWords(uint32_t *a, uint32_t *b, unsigned n)
{
	for (unsigned i = 0U; i < n; ++i) {
		const uint32_t t = a[i];
		a[i] = b[i];
		b[i] = t;
	}
}

/* Blocks 10/11 and 20/21 are two scan banks with their own resting levels. The
 * tracker has one baseline, so give it the one that belongs to this frame. */
void
selectBanks(const struct hes_touch_frame &frame)
{
	if (gMutualBank >= 0 && gMutualBank != frame.mutual_bank) {
		swapWords(gTracker.baseline, gParked.mutual, HES_TOUCH_CELLS);
		const unsigned samples = gTracker.base_samples;
		const bool ready = gTracker.baseline_ready;
		gTracker.base_samples = gParked.samples;
		gTracker.baseline_ready = gParked.ready;
		gParked.samples = samples;
		gParked.ready = ready;
	}
	gMutualBank = frame.mutual_bank;
	if (!frame.self) {
		return;
	}
	if (gSelfBank >= 0 && gSelfBank != frame.self_bank) {
		swapWords(gTracker.self_base, gParked.self, HES_TOUCH_SELF_LINES);
		const unsigned selfSamples = gTracker.self_samples;
		const bool ready = gTracker.self_ready;
		gTracker.self_samples = gParked.selfSamples;
		gTracker.self_ready = gParked.selfReady;
		gParked.selfSamples = selfSamples;
		gParked.selfReady = ready;
	}
	gSelfBank = frame.self_bank;
}

/* ---- Contacts ---- */
void
cancelContacts()
{
	if (!gHidActive) {
		gPrev.count = 0U;
		gCancelPending = false;
		return;
	}
	/* A rejected report is sent again on the next tick. */
	gCancelPending = hes_touch_hid_cancel() != 0;
	if (!gCancelPending) {
		gPrev.count = 0U;
	}
}

void
publish(const struct hes_touch_contacts &contacts)
{
	if (!gHidActive) {
		return;
	}
	struct hes_touch_contacts next = {};
	struct hes_touch_packet packet = {};
	if (!hes_touch_prepare_packet(&gPrev, &contacts, &next, &packet) ||
	    (packet.live == 0U && packet.lifts == 0U)) {
		return;
	}
	if (hes_touch_hid_publish(&contacts, mach_absolute_time()) == 0) {
		gPrev = next;
		gCancelPending = false; /* this report carried every missing lift */
	}
}

/* Returns true when the panel state changed. */
bool
followPanel()
{
	const bool dark = hes_panel_dark_get();
	const bool changed = dark != gGate.dark;
	if (hes_touch_gate_set_dark(&gGate, dark)) {
		hes_touch_track_set_paused(&gTracker, true);
		cancelContacts();
	} else if (!dark && gTracker.paused) {
		hes_touch_track_set_paused(&gTracker, false);
	}
	if (gCancelPending) {
		cancelContacts();
	}
	return changed;
}

void
handleFrame(const struct hes_touch_frame &frame)
{
	if (!frame.mutual) {
		return;
	}
	selectBanks(frame);
	const bool wasReady = gTracker.baseline_ready;
	/* The step clears the quiet count on the first scan of a touch, so take the
	 * answer from before it as well. */
	bool settled = hes_touch_track_settled(&gTracker);
	bool present = false;
	struct hes_touch_contacts contacts = {};
	if (!hes_touch_track_step(&gTracker, &frame, &present, &contacts)) {
		return;
	}
	settled = settled || hes_touch_track_settled(&gTracker);
	if (!wasReady && gTracker.baseline_ready) {
		printf("HES TOUCH: baseline ready (bank %d, frame %u)\n", gMutualBank, gFrames);
	}
	if (contacts.count > gPeak) {
		if (gPeak == 0U) {
			printf("HES TOUCH: first contact (frame %u, n=%u, x=%u, y=%u)\n",
			       gFrames, contacts.count, contacts.contact[0].x, contacts.contact[0].y);
		}
		gPeak = contacts.count;
	}
	switch (hes_touch_gate_frame(&gGate, present, contacts.count != 0U, settled, gHidActive && gWake != 0U)) {
	case HES_TOUCH_GATE_WAKE:
		gWakes++;
		hes_touch_hid_wake();
		break;
	case HES_TOUCH_GATE_PUBLISH:
		publish(contacts);
		break;
	case HES_TOUCH_GATE_SWALLOW:
		break;
	}
}

/* The controller answers but has nothing new: no finger is on the glass. That
 * is as good as a run of empty scans. */
void
handleSilence()
{
	cancelContacts();
	hes_touch_track_reset_contacts(&gTracker);
	if (!gTracker.paused) {
		gTracker.quiet_frames = HES_TOUCH_TRACK_SETTLE_FRAMES;
	}
	hes_touch_gate_idle(&gGate);
}

void
frameLoop()
{
	unsigned failures = 0U;
	bool silent = false;
	uint64_t lastMs = nowMs();
	uint64_t lastDiagMs = lastMs;
	unsigned diagCount = 0U;
	for (;;) {
		const bool fired = waitForFrame(failures >= kBackoffAfter ? kBackoffMs : kPollMs);
		if (hes_touch_dma_halted()) {
			return;
		}
		if (followPanel()) {
			lastMs = nowMs();
			silent = false;
		}
		if (gHidActive) {
			hes_touch_hid_poll_pairing();
		}

		struct hes_touch_frame frame = {};
		Read result = Read::New;
		if (!fired || gFrameLen == 0U) {
			result = probeHeader();
		}
		if (result == Read::New) {
			result = readFrame(&frame);
		}
		switch (result) {
		case Read::New:
			failures = 0U;
			silent = false;
			lastMs = nowMs();
			if (gFrames++ == 0U) {
				printf("HES TOUCH: first frame, %u bytes, %u blocks, irq=%d\n",
				       frame.header.length, frame.header.blocks, fired ? 1 : 0);
			}
			if (fired) {
				gIrqFrames++;
			}
			handleFrame(frame);
			{
				const uint64_t now = nowMs();
				const bool milestone = (gFrames == 16U || gFrames == 100U);
				const bool periodic = (gPeak == 0U && diagCount < 6U && now - lastDiagMs >= 5000ULL);
				if (milestone || periodic) {
					if (periodic) {
						lastDiagMs = now;
						diagCount++;
					}
					printf("HES TOUCH: diag frames=%u irq=%u bad=%u bus=%u bank=%d/%d base=%u/%d "
					       "quiet=%u maxd=%u self=%u/%u live=%u peak=%u hid=%d\n",
					       gFrames, gIrqFrames, gBadFrames, gBusErrors, gMutualBank, gSelfBank,
					       gTracker.base_samples, gTracker.baseline_ready ? 1 : 0,
					       gTracker.quiet_frames, gTracker.last_max_delta,
					       gTracker.last_self_max, gTracker.last_self_changed,
					       gPrev.count, gPeak, gHidActive ? 1 : 0);
				}
			}
			continue;
		case Read::Same:
			failures = 0U;
			break;
		case Read::Bad:
			gBadFrames++;
			failures++;
			break;
		case Read::Bus:
			gBusErrors++;
			failures++;
			if (!hes_touch_dma_halted() && (rd(gVote, kVoteReg) & kVoteBits) != kVoteBits) {
				printf("HES TOUCH: clock vote lost, %s\n", clocksOn() ? "restored" : "not restored");
			}
			break;
		}
		if (silent || nowMs() - lastMs < kSilentMs) {
			continue;
		}
		if (result == Read::Same) {
			handleSilence();
			silent = true;
		} else if (gPrev.count != 0U) {
			/* We lost sight of the glass. Lift, but keep the gate as it is. */
			cancelContacts();
			hes_touch_track_reset_contacts(&gTracker);
		}
	}
}

/* ---- Worker ---- */
void
run()
{
	setStage("wait-display");
	while (!hes_display_first_flip_seen()) {
		IOSleep(50);
	}

	setStage("map");
	if (!mapAll()) {
		printf("HES TOUCH: MMIO mapping failed\n");
		return;
	}
	setStage("clocks");
	if (!clocksOn()) {
		printf("HES TOUCH: QUPv3 clocks did not start\n");
		return;
	}
	uint32_t rates[HES_TOUCH_DFS_LEVELS];
	readDfsRates(rates);
	setStage("pads");
	if (!padsOn()) {
		return;
	}
	setStage("power");
	if (!powerOn()) {
		printf("HES TOUCH: power-on failed\n");
		return;
	}

	setStage("dma");
	const struct hes_touch_dma_config config = { gSe.base, gWrapper.base, rates };
	const int rc = hes_touch_dma_start(&config);
	if (rc != 0) {
		printf("HES TOUCH: DMA start rc=%d\n", rc);
		return;
	}

	setStage("identify");
	if (!identify()) {
		hes_touch_dma_stop();
		return;
	}
	gAddressesOk = checkInfo();
	char dma[192];
	(void)hes_touch_dma_format(dma, sizeof(dma));
	printf("HES TOUCH: THESCI1500 variant=%u frame=0x%x cmd=0x%x info=%s %s\n", gVersion.variant,
	       gVersion.frame_address, gVersion.command_address, gAddressesOk ? "ok" : "mismatch", dma);
	if (gLevel < 2U) {
		hes_touch_dma_stop();
		setStage("identified");
		return;
	}
	if (!gAddressesOk) {
		/* Never write to a register the controller did not confirm. */
		hes_touch_dma_stop();
		return;
	}

	setStage("start");
	hes_touch_track_init(&gTracker);
	irqOn();
	if (!startScanning()) {
		irqOff();
		hes_touch_dma_stop();
		return;
	}
	if (gLevel >= 3U) {
		const int hid = hes_touch_hid_start(&gMap);
		gHidActive = hid == 0;
		if (!gHidActive) {
			printf("HES TOUCH: HID start rc=%d, tracking only\n", hid);
		}
	}

	setStage("running");
	frameLoop();

	irqOff();
	cancelContacts();
	hes_touch_dma_stop();
	setStage("halted");
	printf("HES TOUCH: stopped after %u frames\n", gFrames);
}

void
worker(void *, wait_result_t)
{
	run();
	thread_terminate(current_thread());
}

} // namespace

extern "C" void
baldur_touch_start(void)
{
	if (__atomic_exchange_n(&gStarted, 1U, __ATOMIC_ACQ_REL) != 0U) {
		return;
	}
	(void)PE_parse_boot_argn("hes-touch", &gLevel, sizeof(gLevel));
	if (gLevel == 0U) {
		return;
	}
	if (gLevel > 3U) {
		gLevel = 3U;
	}
	uint32_t orient = 0U, land = 0U, gpu = 1U;
	(void)PE_parse_boot_argn("hes-touch-wake", &gWake, sizeof(gWake));
	(void)PE_parse_boot_argn("hes-touch-orient", &orient, sizeof(orient));
	(void)PE_parse_boot_argn("tb-land", &land, sizeof(land));
	(void)PE_parse_boot_argn("fb-gpu", &gpu, sizeof(gpu));
	hes_touch_map_init(&gMap, land, gpu, orient);

	thread_t thread = THREAD_NULL;
	if (kernel_thread_start(&worker, nullptr, &thread) != KERN_SUCCESS) {
		setStage("no-thread");
		printf("HES TOUCH: worker thread failed\n");
		return;
	}
	thread_deallocate(thread);
}

extern "C" size_t
baldur_touch_format_status(char *buf, size_t cap)
{
	if (!buf || cap == 0U) {
		return 0U;
	}
	const int n = snprintf(buf, cap,
	    "HES-TOUCH lvl=%u stage=%s ver=%d/%u info=%d irq=%d:%u frames=%u/%u bad=%u bus=%u "
	    "base=%d hid=%d live=%u peak=%u dark=%d wakes=%u land=%u orient=%u ",
	    gLevel, __atomic_load_n(&gStage, __ATOMIC_ACQUIRE), gVersionOk ? 1 : 0, gVersion.variant,
	    gAddressesOk ? 1 : 0, gIrqAttached ? 1 : 0, __atomic_load_n(&gIsrCount, __ATOMIC_RELAXED),
	    gIrqFrames, gFrames, gBadFrames, gBusErrors, gTracker.baseline_ready ? 1 : 0, gHidActive ? 1 : 0,
	    gPrev.count, gPeak, gGate.dark ? 1 : 0, gWakes, gMap.land, gMap.orient);
	if (n <= 0) {
		buf[0] = '\0';
		return 0U;
	}
	const size_t used = static_cast<size_t>(n);
	if (used >= cap) {
		return cap - 1U;
	}
	return used + hes_touch_dma_format(buf + used, cap - used);
}

extern "C" int
baldur_touch_get_sense_mode(void)
{
	return 0;
}

extern "C" int
baldur_touch_set_sense_mode(int mode)
{
	(void)mode;
	return ENOTSUP;
}
