// SPDX-License-Identifier: BSD-2-Clause-Patent
/*
 * HES-W00 camera census, sensor chip-ID read and PMH0101 flash LED glue.
 *
 * Boot arguments:
 *   hes-camera  0 off (default), 1 read-only census, 2 also read sensor IDs,
 *               3 also prepare stream plans in memory (no sensor programming)
 *   hes-flash   0 off (default), 1 read-only census, 2 one short torch pulse
 *
 * A read from a camera or QUP block without a clock can hang the bus. The
 * clock and power registers of this SoC are not confirmed yet, so their
 * offsets are boot arguments too. Zero (default) keeps the block closed:
 *   from CAMCC: hes-cam-gdsc, hes-cam-ahb, hes-cam-cci, hes-cam-phy1, hes-cam-phy4
 *   from GCC:   hes-cam-qup-ahb, hes-cam-se8
 *
 * Nothing here enables a clock, a rail or a pad.
 */
#include <IOKit/IODeviceMemory.h>
#include <IOKit/IOLib.h>
#include <kern/clock.h>
#include <kern/sched_prim.h>
#include <kern/thread.h>
#include <mach/mach_time.h>
#include <pexpert/pexpert.h>
#include <stdint.h>
#include <string.h>

#include "HesCameraHw.h"
#include "HesCameraProto.h"

extern "C" {
bool hes_display_first_flip_seen(void);
int baldur_spmi_read8(uint32_t bus, uint32_t ppid, uint8_t reg, uint8_t *val_out) __attribute__((weak_import));
int baldur_spmi_write8(uint32_t bus, uint32_t ppid, uint8_t reg, uint8_t val) __attribute__((weak_import));

void baldur_camera_start(void);
size_t baldur_cam_run_phase0_census(char *dst, size_t cap);
size_t baldur_cam_format_status(char *dst, size_t cap);
int baldur_cam_trigger_probe(int mode);
}

namespace {

// BSD errno values, returned to the sysctl handler.
constexpr int kErrPerm = 1, kErrIO = 5, kErrBusy = 16, kErrInvalid = 22;

constexpr unsigned kFlipPollMs = 50, kFlipPolls = 200; // 10 s
constexpr unsigned kOffRetries = 50, kOffRetryMs = 20;

struct Window {
	IOMemoryMap *map;
	volatile uint32_t *words;
};

enum GateId { kGdsc, kCamAhb, kCciClk, kPhy1Clk, kPhy4Clk, kQupAhb, kSe8Clk, kGateCount };
enum class GateKind { Gdsc, Branch, Voted };

struct Gate {
	const char *arg;
	GateKind kind;
	uint32_t base, size;
};

constexpr Gate kGates[kGateCount] = {
	{ "hes-cam-gdsc",    GateKind::Gdsc,   HES_CAMCC_BASE, HES_CAMCC_SIZE },
	{ "hes-cam-ahb",     GateKind::Branch, HES_CAMCC_BASE, HES_CAMCC_SIZE },
	{ "hes-cam-cci",     GateKind::Branch, HES_CAMCC_BASE, HES_CAMCC_SIZE },
	{ "hes-cam-phy1",    GateKind::Branch, HES_CAMCC_BASE, HES_CAMCC_SIZE },
	{ "hes-cam-phy4",    GateKind::Branch, HES_CAMCC_BASE, HES_CAMCC_SIZE },
	{ "hes-cam-qup-ahb", GateKind::Voted,  HES_GCC_BASE,   HES_GCC_PROBE_SIZE },
	{ "hes-cam-se8",     GateKind::Voted,  HES_GCC_BASE,   HES_GCC_PROBE_SIZE }
};

constexpr unsigned kCciGates = 1U << kGdsc | 1U << kCamAhb | 1U << kCciClk;
constexpr unsigned kPhy1Gates = 1U << kGdsc | 1U << kCamAhb | 1U << kPhy1Clk;
constexpr unsigned kPhy4Gates = 1U << kGdsc | 1U << kCamAhb | 1U << kPhy4Clk;
constexpr unsigned kSe8Gates = 1U << kQupAhb | 1U << kSe8Clk;

// Fixed before the worker starts.
uint32_t started, cameraLevel, flashLevel;
uint32_t gateOffsets[kGateCount];

// Held by whoever touches the hardware or the report buffers.
uint32_t busy;
bool cciDead, se8Dead; // a timed-out controller is not used again

struct Report {
	char text[768];
	size_t len;
};
Report census, status;

#define REPORT(r, ...) do { \
	printf("HES CAMERA: " __VA_ARGS__); \
	if ((r).len < sizeof((r).text) - 1) { \
		const int n_ = snprintf((r).text + (r).len, sizeof((r).text) - (r).len, __VA_ARGS__); \
		if (n_ > 0) { \
			const size_t room_ = sizeof((r).text) - 1 - (r).len; \
			(r).len += static_cast<size_t>(n_) < room_ ? static_cast<size_t>(n_) : room_; \
		} \
	} \
} while (0)

void clearReport(Report &r)
{
	r.len = 0;
	r.text[0] = '\0';
}

bool acquire()
{
	return __atomic_exchange_n(&busy, 1U, __ATOMIC_ACQUIRE) == 0U;
}

void release()
{
	__atomic_store_n(&busy, 0U, __ATOMIC_RELEASE);
}

uint64_t nowMs()
{
	uint64_t ns = 0;
	absolutetime_to_nanoseconds(mach_absolute_time(), &ns);
	return ns / 1000000ULL;
}

bool mapWindow(Window &w, uint64_t pa, uint64_t len, bool writable = false)
{
	constexpr uint64_t mask = 0x3FFFULL;
	const uint64_t skew = pa & mask;
	const uint64_t size = (skew + len + mask) & ~mask;
	const IOOptionBits options = kIOMapAnywhere | kIOMapInhibitCache | (writable ? 0 : kIOMapReadOnly);
	w.words = nullptr;
	IODeviceMemory *mem = IODeviceMemory::withRange(pa & ~mask, size);
	w.map = mem ? mem->map(options) : nullptr;
	OSSafeReleaseNULL(mem);
	if (!w.map || w.map->getLength() < size) {
		OSSafeReleaseNULL(w.map);
		return false;
	}
	w.words = reinterpret_cast<volatile uint32_t *>(w.map->getVirtualAddress() + skew);
	return true;
}

void unmapWindow(Window &w)
{
	w.words = nullptr;
	OSSafeReleaseNULL(w.map);
}

uint32_t rd(const Window &w, uint32_t off)
{
	volatile uint32_t *addr = &w.words[off / 4];
	uint32_t v;
#if defined(__aarch64__)
	// Explicit non-writeback load so Gunyah Stage-2 sets ESR_EL2.ISV=1.
	__asm__ volatile("ldr %w0, [%1]" : "=r"(v) : "r"(addr) : "memory");
	__asm__ volatile("dsb ld" ::: "memory");
#else
	v = *addr;
#endif
	return v;
}

void wr(const Window &w, uint32_t off, uint32_t v)
{
	volatile uint32_t *addr = &w.words[off / 4];
#if defined(__aarch64__)
	__asm__ volatile("dsb sy" ::: "memory");
	__asm__ volatile("str %w0, [%1]" :: "r"(v), "r"(addr) : "memory");
	__asm__ volatile("dsb sy" ::: "memory");
#else
	*addr = v;
#endif
}

/* ---- Gates and pads ---- */

bool gateRunning(unsigned id, const Window &w)
{
	const uint32_t v = rd(w, 0);
	switch (kGates[id].kind) {
	case GateKind::Gdsc:   return hes_cam_gdsc_on(v);
	case GateKind::Branch: return hes_cam_branch_running(v);
	case GateKind::Voted:  return hes_cam_voted_branch_running(v);
	}
	return false;
}

bool gateOpen(unsigned id, const char **why)
{
	const Gate &g = kGates[id];
	*why = g.arg;
	if (!hes_cam_gate_offset_valid(gateOffsets[id], g.size))
		return false;
	Window w;
	if (!mapWindow(w, static_cast<uint64_t>(g.base) + gateOffsets[id], 4))
		return false;
	const bool running = gateRunning(id, w);
	unmapWindow(w);
	return running;
}

// In table order: the power domain is checked before its clocks.
bool gatesOpen(unsigned set, const char **why)
{
	for (unsigned id = 0; id < kGateCount; ++id) {
		if ((set >> id & 1U) != 0U && !gateOpen(id, why))
			return false;
	}
	return true;
}

bool readPin(uint32_t gpio, uint32_t *ctl, uint32_t *io)
{
	Window w;
	if (!mapWindow(w, HES_TLMM_BASE + static_cast<uint64_t>(gpio) * HES_TLMM_PIN_STRIDE, 8))
		return false;
	*ctl = rd(w, HES_TLMM_PIN_CTL);
	*io = rd(w, HES_TLMM_PIN_IO);
	unmapWindow(w);
	return true;
}

/* ---- Read-only census ---- */

struct Block {
	const char *name;
	uint32_t base;
	unsigned gates;
	uint32_t regs[4];
};

const Block kBlocks[] = {
	{ "CAMCC",   HES_CAMCC_BASE, 0, { 0x0, 0x4, 0x8, 0xC } },
	{ "CCI0",    HES_CAM_CCI0_BASE, kCciGates,
	  { HES_CCI_HW_VERSION, HES_CCI_SCL_CTL(HES_CAM_REAR_CCI_MASTER), HES_CCI_IRQ_MASK, HES_CCI_IRQ_STATUS } },
	{ "CSIPHY1", HES_CAM_CSIPHY1_BASE, kPhy1Gates, { 0x0, 0x4, 0x8, 0xC } },
	{ "CSIPHY4", HES_CAM_CSIPHY4_BASE, kPhy4Gates, { 0x0, 0x4, 0x8, 0xC } },
	{ "SE8",     HES_CAM_SE8_BASE, kSe8Gates,
	  { HES_GENI_STATUS, HES_GENI_SER_M_CLK_CFG, HES_GENI_FW_REVISION, HES_GENI_M_IRQ_STATUS } }
};

void runCensus()
{
	clearReport(census);
	static const uint32_t pins[] = {
		HES_CAM_FRONT_RESET_GPIO, HES_CAM_REAR_RESET_GPIO, HES_CAM_REAR_SDA_GPIO, HES_CAM_REAR_SCL_GPIO
	};
	for (uint32_t gpio : pins) {
		uint32_t ctl = 0, io = 0;
		if (readPin(gpio, &ctl, &io))
			REPORT(census, "GPIO%u ctl=%08x io=%x\n", gpio, ctl, io);
		else
			REPORT(census, "GPIO%u map failed\n", gpio);
	}
	for (const Block &b : kBlocks) {
		const char *why = nullptr;
		if (!gatesOpen(b.gates, &why)) {
			REPORT(census, "%s skipped: %s unset or off\n", b.name, why);
			continue;
		}
		Window w;
		if (!mapWindow(w, b.base, 0x1000)) {
			REPORT(census, "%s map failed\n", b.name);
			continue;
		}
		uint32_t v[4];
		for (unsigned i = 0; i < 4; ++i)
			v[i] = rd(w, b.regs[i]);
		unmapWindow(w);
		REPORT(census, "%s [%x]=%08x [%x]=%08x [%x]=%08x [%x]=%08x\n", b.name,
		       b.regs[0], v[0], b.regs[1], v[1], b.regs[2], v[2], b.regs[3], v[3]);
	}
}

/* ---- Sensor chip IDs ---- */

// Keep the read-only gate windows for the lifetime of the transaction.
// Loss of a gate latches the bus closed, including timeout cleanup writes.
struct SensorBus {
	Window gates[kGateCount] = {};
	Window controller = {};
	bool lost = false;

	~SensorBus()
	{
		unmapWindow(controller);
		for (Window &gate : gates)
			unmapWindow(gate);
	}

	bool open(unsigned set, const char **why)
	{
		for (unsigned i = 0; i < kGateCount; ++i) {
			if (!(set & (1U << i)))
				continue;
			const Gate &g = kGates[i];
			*why = g.arg;
			if (!hes_cam_gate_offset_valid(gateOffsets[i], g.size) ||
			    !mapWindow(gates[i], static_cast<uint64_t>(g.base) + gateOffsets[i], 4) ||
			    !gateRunning(i, gates[i]))
				return false;
		}
		return true;
	}

	bool running()
	{
		for (unsigned i = 0; i < kGateCount && !lost; ++i)
			if (gates[i].map && !gateRunning(i, gates[i]))
				lost = true;
		return !lost;
	}
};

uint32_t ioRead(void *ctx, uint32_t off)
{
	SensorBus &bus = *static_cast<SensorBus *>(ctx);
	return bus.running() ? rd(bus.controller, off) : UINT32_MAX;
}

void ioWrite(void *ctx, uint32_t off, uint32_t v)
{
	SensorBus &bus = *static_cast<SensorBus *>(ctx);
	if (bus.running())
		wr(bus.controller, off, v);
}

void ioDelay(void *, uint32_t us)
{
	IODelay(us);
}

bool probeSensor(bool rear, bool prepare)
{
	const char *name = rear ? "rear" : "front";
	bool &dead = rear ? cciDead : se8Dead;
	const char *why = nullptr;
	if (dead) {
		REPORT(status, "%s skipped: previous timeout or clock loss\n", name);
		return false;
	}
	uint32_t ctl = 0, io = 0;
	if (!readPin(rear ? HES_CAM_REAR_RESET_GPIO : HES_CAM_FRONT_RESET_GPIO, &ctl, &io) ||
	    !hes_cam_reset_released(ctl, io)) {
		REPORT(status, "%s skipped: sensor held in reset\n", name);
		return false;
	}
	if (rear) {
		static const uint32_t pins[] = { HES_CAM_REAR_SDA_GPIO, HES_CAM_REAR_SCL_GPIO };
		for (uint32_t gpio : pins) {
			if (!readPin(gpio, &ctl, &io) || !hes_cam_bus_pin_idle(ctl, io)) {
				REPORT(status, "rear skipped: GPIO%u not an idle, powered bus pin\n", gpio);
				return false;
			}
		}
	}
	const unsigned controller = rear ? kCciGates : kSe8Gates;
	const unsigned phy = rear ? kPhy1Gates : kPhy4Gates;
	SensorBus bus;
	hes_cam_prep plan = {};
	const bool open = bus.open(controller | (prepare ? phy : 0U), &why);
	if (!open || (prepare && !hes_cam_prep_begin(&plan, rear ? HES_CAM_REAR : HES_CAM_FRONT, open))) {
		REPORT(status, "%s skipped: %s unset or off\n", name, why);
		return false;
	}
	if (!mapWindow(bus.controller, rear ? HES_CAM_CCI0_BASE : HES_CAM_SE8_BASE,
	               rear ? HES_CAM_CCI0_SIZE : HES_CAM_SE8_SIZE, true)) {
		REPORT(status, "%s skipped: map failed\n", name);
		return false;
	}
	const hes_cam_io ops = { &bus, &ioRead, &ioWrite, &ioDelay };
	for (uint16_t reg : hes_cam_id_regs) {
		const hes_cam_id_request req = {
			static_cast<uint8_t>(rear ? HES_CAM_REAR_ADDR : HES_CAM_FRONT_ADDR), 2, reg
		};
		uint16_t id = 0;
		const hes_cam_result rc = rear ? hes_cci_read_id(&ops, HES_CAM_REAR_CCI_MASTER, &req, &id)
		                               : hes_se_read_id(&ops, &req, &id);
		if (bus.lost) {
			dead = true;
			REPORT(status, "%s aborted: clock lost\n", name);
			return false;
		}
		if (prepare)
			hes_cam_prep_id(&plan, rc, reg, id);
		if (rc == HES_CAM_OK) {
			const hes_cam_id_match *match = hes_cam_find_id(reg, id);
			REPORT(status, "%s reg=%04x id=%04x %s\n", name, reg, id, match ? match->name : "unknown");
			if (match)
				break;
			continue;
		}
		REPORT(status, "%s reg=%04x %s\n", name, reg, hes_cam_result_name(rc));
		if (rc == HES_CAM_TIMEOUT)
			dead = true;
		// A sensor may reject a register it does not have. Anything else is final.
		if (rc != HES_CAM_NACK && rc != HES_CAM_BAD_ID)
			break;
	}
	if (!prepare)
		return !dead;
	// RAW10 planning loads only. Never submit this candidate configuration.
	const hes_cam_mode mode = { rear ? 4U : 2U, 10U, rear ? 240000000U : 120000000U, 400000000U };
	if (!hes_cam_prep_plan(&plan, bus.running(), &mode)) {
		REPORT(status, "%s prep skipped: stage=%u clocks=%u\n", name,
		       static_cast<unsigned>(plan.stage), bus.lost ? 0U : 1U);
		return false;
	}
	const hes_cam_dphy &t = plan.timing;
	REPORT(status, "%s %s@36 CSIPHY%u dry run: mask=%x bps/lane=%u hs=%uns clk=%uns\n",
	       name, rear ? "CCI0.M1" : "SE8", t.phy, t.lane_mask, t.lane_bps, t.hs_settle_ns, t.clk_settle_ns);
	if (rear)
		REPORT(status, "rear standby plan: %u CCI words\n", static_cast<unsigned>(plan.cci_words));
	else
		REPORT(status, "front standby plan: %02x %02x %02x\n", plan.se8[0], plan.se8[1], plan.se8[2]);
	return true;
}

/* ---- Flash LED ---- */

int spmiRead(void *, uint32_t ppid, uint8_t reg, uint8_t *value)
{
	return baldur_spmi_read8 ? baldur_spmi_read8(HES_FLASH_SPMI_BUS, ppid, reg, value) : -1;
}

int spmiWrite(void *, uint32_t ppid, uint8_t reg, uint8_t value)
{
	return baldur_spmi_write8 ? baldur_spmi_write8(HES_FLASH_SPMI_BUS, ppid, reg, value) : -1;
}

void sleepMs(void *, uint32_t ms)
{
	IOSleep(ms);
}

void runFlash()
{
	// The census gets no write callback at all.
	const hes_spmi_ops readOnly = { nullptr, &spmiRead, nullptr, nullptr };
	hes_flash_census c = {};
	if (!hes_flash_read_census(&readOnly, HES_FLASH_PPID, &c)) {
		REPORT(status, "flash: SPMI read unavailable\n");
		return;
	}
	REPORT(status, "flash: type=%02x subtype=%02x rev=%02x status=%02x/%02x/%02x %s\n", c.type, c.subtype,
	       c.revision, c.status[0], c.status[1], c.status[2], c.supported ? "supported" : "unknown");
	if (flashLevel != 2)
		return;

	const hes_spmi_ops ops = { nullptr, &spmiRead, &spmiWrite, &sleepMs };
	// Even with 12.5 mA instead of 5 mA steps this stays within the policy cap.
	const hes_flash_request pulse = { HES_FLASH_MODE_TORCH, HES_FLASH_LED0_CHANNELS, 40, 100 };
	const uint64_t begin = nowMs();
	hes_flash_result rc = hes_flash_torch_pulse(&ops, HES_FLASH_PPID, &pulse);
	REPORT(status, "flash: torch %u mA %u ms: %s (%llu ms in all)\n", pulse.current_ma, pulse.duration_ms,
	       hes_flash_result_name(rc), static_cast<unsigned long long>(nowMs() - begin));
	if (rc != HES_FLASH_OFF_FAILED)
		return;
	bool off = false;
	for (unsigned i = 0; i < kOffRetries && !off; ++i) {
		IOSleep(kOffRetryMs);
		off = hes_flash_turn_off(&ops, HES_FLASH_PPID);
	}
	REPORT(status, "flash: late turn-off %s\n", off ? "confirmed" : "NOT CONFIRMED, power off the tablet");
}

/* ---- Worker ---- */

void worker(void *, wait_result_t)
{
	unsigned polls = 0;
	while (!hes_display_first_flip_seen() && polls++ < kFlipPolls)
		IOSleep(kFlipPollMs);
	clearReport(status);
	REPORT(status, "camera=%u flash=%u\n", cameraLevel, flashLevel);
	if (cameraLevel >= 1)
		runCensus();
	if (cameraLevel >= 2) {
		probeSensor(true, cameraLevel == 3);
		probeSensor(false, cameraLevel == 3);
	}
	if (flashLevel >= 1)
		runFlash();
	release();
}

// The sysctl readers only copy what the worker or a trigger recorded.
size_t copyReport(const Report &r, bool enabled, char *dst, size_t cap)
{
	if (!dst || !cap)
		return 0;
	const char *text = "off";
	const bool owned = enabled && acquire();
	if (enabled)
		text = owned ? r.text : "busy";
	size_t n = strnlen(text, sizeof(r.text) - 1);
	if (n >= cap)
		n = cap - 1;
	memcpy(dst, text, n);
	dst[n] = '\0';
	if (owned)
		release();
	return n;
}

} // namespace

extern "C" void baldur_camera_start(void)
{
	if (__atomic_exchange_n(&started, 1U, __ATOMIC_ACQ_REL))
		return;
	uint32_t camera = 0, flash = 0;
	(void)PE_parse_boot_argn("hes-camera", &camera, sizeof(camera));
	(void)PE_parse_boot_argn("hes-flash", &flash, sizeof(flash));
	// Unknown levels mean off.
	camera = camera <= 3 ? camera : 0;
	flash = flash <= 2 ? flash : 0;
	if (!camera && !flash)
		return;
	for (unsigned id = 0; id < kGateCount; ++id)
		(void)PE_parse_boot_argn(kGates[id].arg, &gateOffsets[id], sizeof(gateOffsets[id]));

	(void)acquire(); // released by the worker
	__atomic_store_n(&flashLevel, flash, __ATOMIC_RELEASE);
	__atomic_store_n(&cameraLevel, camera, __ATOMIC_RELEASE);
	thread_t thread = THREAD_NULL;
	if (kernel_thread_start(&worker, nullptr, &thread) == KERN_SUCCESS)
		thread_deallocate(thread);
	else
		printf("HES CAMERA: worker start failed\n"); // stays busy: no access at all
}

extern "C" size_t baldur_cam_run_phase0_census(char *dst, size_t cap)
{
	return copyReport(census, __atomic_load_n(&cameraLevel, __ATOMIC_ACQUIRE) != 0, dst, cap);
}

extern "C" size_t baldur_cam_format_status(char *dst, size_t cap)
{
	const bool enabled = __atomic_load_n(&cameraLevel, __ATOMIC_ACQUIRE) != 0 ||
	    __atomic_load_n(&flashLevel, __ATOMIC_ACQUIRE) != 0;
	return copyReport(status, enabled, dst, cap);
}

// 1 repeats the census, 2 the chip-ID read, 3 the dry run. The boot argument is the ceiling
// and the flash LED can not be triggered from here.
extern "C" int baldur_cam_trigger_probe(int mode)
{
	if (mode < 1 || mode > 3)
		return kErrInvalid;
	if (static_cast<uint32_t>(mode) > __atomic_load_n(&cameraLevel, __ATOMIC_ACQUIRE))
		return kErrPerm;
	if (!acquire())
		return kErrBusy;
	int rc = 0;
	if (mode == 1) {
		runCensus();
	} else {
		clearReport(status);
		const bool rear = probeSensor(true, mode == 3);
		const bool front = probeSensor(false, mode == 3);
		if ((mode == 3 && (!rear || !front)) || (cciDead && se8Dead))
			rc = kErrIO;
	}
	release();
	return rc;
}
