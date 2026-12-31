// SPDX-License-Identifier: BSD-2-Clause-Patent
#include <IOKit/IODeviceMemory.h>
#include <IOKit/IOLib.h>
#include <kern/clock.h>
#include <kern/sched_prim.h>
#include <kern/thread.h>
#include <mach/mach_time.h>
#include <pexpert/pexpert.h>
#include <stdint.h>

#include "HesAudioGeniI2c.h"
#include "HesAudioHapticsHw.h"
#include "HesAw8693xProto.h"
#include "HesLpassClockProto.h"
#include "HesWcd939xProto.h"

extern "C" bool hes_display_first_flip_seen(void);
extern "C" void baldur_audio_start(void);
extern "C" bool hes_lpass_swr_clocks_running(uint32_t base);

namespace {
uint32_t started, probe, haptics;
uint32_t triggerReady, triggerBusy;
hes_lpass_clocks lpassClocks = {};
uint32_t lpassConfigured;

struct Window {
	IOMemoryMap *map = nullptr;
	volatile uint32_t *words = nullptr;

	~Window() { OSSafeReleaseNULL(map); }
};

bool mapWindow(Window &w, uint64_t pa, uint64_t len, bool writable = false)
{
	if (writable && (pa != HES_AW_SE_BASE || len != HES_AUDIO_SE_SIZE))
		return false;
	constexpr uint64_t mask = 0x3FFFULL;
	const uint64_t skew = pa & mask;
	const uint64_t size = (skew + len + mask) & ~mask;
	IODeviceMemory *mem = IODeviceMemory::withRange(pa & ~mask, size);
	IOOptionBits options = kIOMapAnywhere | kIOMapInhibitCache;
	if (!writable)
		options |= kIOMapReadOnly;
	w.map = mem ? mem->map(options) : nullptr;
	OSSafeReleaseNULL(mem);
	if (!w.map || w.map->getLength() < size)
		return false;
	w.words = reinterpret_cast<volatile uint32_t *>(w.map->getVirtualAddress() + skew);
	return true;
}

uint32_t read32(void *ctx, uint32_t offset)
{
	volatile uint32_t *addr = &static_cast<Window *>(ctx)->words[offset / 4];
	uint32_t value;
#if defined(__aarch64__)
	// Explicit non-writeback load so Gunyah Stage-2 sets ESR_EL2.ISV=1.
	__asm__ volatile("ldr %w0, [%1]" : "=r"(value) : "r"(addr) : "memory");
	__asm__ volatile("dsb ld" ::: "memory");
#else
	value = *addr;
#endif
	return value;
}

// Only installed on the dedicated QUP4 SE3 window. All offsets are SE-relative.
void writeAW(void *ctx, uint32_t offset, uint32_t value)
{
	volatile uint32_t *addr = &static_cast<Window *>(ctx)->words[offset / 4];
#if defined(__aarch64__)
	__asm__ volatile("dsb sy" ::: "memory");
	__asm__ volatile("str %w0, [%1]" :: "r"(value), "r"(addr) : "memory");
	__asm__ volatile("dsb sy" ::: "memory");
#else
	*addr = value;
#endif
}

void delayUs(void *, uint32_t us)
{
	IODelay(us);
}

uint64_t nowUs(void *)
{
	uint64_t ns = 0;
	absolutetime_to_nanoseconds(mach_absolute_time(), &ns);
	return ns / 1000ULL;
}

constexpr uint32_t kAwClocks[] = {
	HES_AW_GCC_M_AHB_CBCR, HES_AW_GCC_S_AHB_CBCR,
	HES_AW_GCC_CORE_CBCR, HES_AW_GCC_SE_CBCR
};
constexpr uint32_t kFsClocks[] = {
	HES_FS_GCC_S_AHB_CBCR, HES_FS_GCC_CORE_CBCR, HES_FS_GCC_SE_CBCR
};
constexpr uint32_t kWcdClocks[] = {
	HES_WCD_GCC_M_AHB_CBCR, HES_WCD_GCC_S_AHB_CBCR,
	HES_WCD_GCC_CORE_CBCR, HES_WCD_GCC_SE_CBCR
};

bool clocksRunning(const uint32_t *cbcrs, size_t count, uint32_t *offReg, uint32_t *offVal)
{
	for (size_t i = 0; i < count; ++i) {
		Window w;
		if (!mapWindow(w, static_cast<uint64_t>(HES_AUDIO_GCC_BASE) + cbcrs[i], 4)) {
			*offReg = cbcrs[i];
			*offVal = UINT32_MAX;
			return false;
		}
		const uint32_t val = read32(&w, 0);
		if (val == UINT32_MAX || (val & HES_AUDIO_GCC_CLK_OFF) != 0U) {
			*offReg = cbcrs[i];
			*offVal = val;
			return false;
		}
	}
	return true;
}

bool censusSE(const char *name, uint32_t pa, const uint32_t *cbcrs, size_t count)
{
	uint32_t offReg = 0, offVal = 0;
	if (!clocksRunning(cbcrs, count, &offReg, &offVal)) {
		printf("HES AUDIO: %s @%08x skipped (GCC clock off: %05x=%08x)\n",
		       name, pa, offReg, offVal);
		return false;
	}
	Window w;
	if (!mapWindow(w, pa, HES_AUDIO_SE_SIZE)) {
		printf("HES AUDIO: %s map failed\n", name);
		return false;
	}
	const uint32_t fw = read32(&w, GENI_FW_REVISION_RO);
	const uint32_t irq = read32(&w, GENI_M_IRQ_STATUS);
	const uint32_t clk = read32(&w, GENI_SER_M_CLK_CFG);
	printf("HES AUDIO: %s @%08x fw=%08x irq=%08x clk=%08x i2c=%d\n",
	       name, pa, fw, irq, clk, hes_geni_is_i2c(fw) ? 1 : 0);
	return hes_geni_is_i2c(fw) && clk != UINT32_MAX && (clk & 1U);
}

// Accept only absolute addresses in the first MiB of the GCC window.
// A clock vote or a SWR master register cannot qualify a branch.
uint32_t cbcrArg(const char *name)
{
	uint64_t pa = 0;
	if (!PE_parse_boot_argn(name, &pa, sizeof(pa)) || pa < HES_AUDIO_GCC_BASE ||
	    pa >= HES_AUDIO_GCC_BASE + 0x100000U)
		return 0;
	return static_cast<uint32_t>(pa);
}

bool readLpassCbcr(void *, uint32_t pa, uint32_t *value)
{
	Window gate;
	if (!mapWindow(gate, pa, sizeof(*value), false))
		return false;
	*value = read32(&gate, 0);
	return true;
}

struct SwrWindow {
	Window master;
	uint32_t base;
};

constexpr uint32_t kSwrSize = 0x1094U; // through slave status

bool readSwr(void *ctx, uint32_t offset, uint32_t *value)
{
	SwrWindow &swr = *static_cast<SwrWindow *>(ctx);
	if ((offset & 3U) || offset >= kSwrSize ||
	    !hes_lpass_swr_clocks_running(swr.base))
		return false;
	*value = read32(&swr.master, offset);
	return *value != UINT32_MAX;
}

bool censusSwr(uint32_t base, hes_wcd939x_link &link)
{
	if (!hes_lpass_swr_clocks_running(base)) {
		printf("HES AUDIO: SWR @%08x skipped (LPASS clocks off or unknown)\n", base);
		return false;
	}
	SwrWindow swr;
	swr.base = base;
	return mapWindow(swr.master, base, kSwrSize) &&
	       hes_wcd939x_read_link(base, readSwr, &swr, &link);
}

void census()
{
	censusSE("QUP4.SE3 AW8693x 5a/5b", HES_AW_SE_BASE, kAwClocks,
	         sizeof(kAwClocks) / sizeof(kAwClocks[0]));
	censusSE("HUB0.SE4 FS192x 50/51", HES_FS_SE_BASE, kFsClocks,
	         sizeof(kFsClocks) / sizeof(kFsClocks[0]));
	if (censusSE("QUP1.SE3 WCD939x 0e", HES_WCD_SE_BASE, kWcdClocks,
	             sizeof(kWcdClocks) / sizeof(kWcdClocks[0]))) {
		// An ID selector would transmit on shared QUP1. Leave codec
		// identity unknown and inspect only already enumerated slaves.
		hes_wcd939x_link rx, tx;
		hes_wcd939x_snapshot snapshot = { HES_WCD_BUS, HES_WCD_ADDR, nullptr, nullptr, nullptr };
		if (censusSwr(HES_WCD_SWR_RX_BASE, rx))
			snapshot.rx = &rx;
		if (censusSwr(HES_WCD_SWR_TX_BASE, tx))
			snapshot.tx = &tx;
		char summary[160];
		const size_t n = hes_wcd939x_format(&snapshot, summary, sizeof(summary));
		if (n && n < sizeof(summary))
			printf("HES AUDIO: %s\n", summary);
	}
	const uint32_t pins[] = {
		HES_AW_LEFT_IRQ_GPIO, HES_AW_RIGHT_IRQ_GPIO,
		HES_AW_LEFT_RESET_GPIO, HES_AW_RIGHT_RESET_GPIO,
		HES_FS_SDZ_GPIO, HES_FS_INTZ_GPIO, HES_WCD_RESET_GPIO
	};
	for (uint32_t pin : pins) {
		Window w;
		if (!mapWindow(w, HES_AUDIO_TLMM_BASE + pin * 0x1000U, 8)) {
			printf("HES AUDIO: GPIO%u map failed\n", pin);
			continue;
		}
		const uint32_t ctl = read32(&w, 0);
		const uint32_t io = read32(&w, 4);
		printf("HES AUDIO: GPIO%u ctl=%08x io=%08x\n", pin, ctl, io);
	}
}

// The GPIO, FS and codec mappings stay read-only. This context owns the
// dedicated AW engine only. Never touch it again after a clock drops.
struct AwBus {
	Window engine;
	Window gates[sizeof(kAwClocks) / sizeof(kAwClocks[0])];
	bool lost = false;

	bool running()
	{
		if (lost)
			return false;
		for (Window &gate : gates) {
			if (read32(&gate, 0) & HES_AUDIO_GCC_CLK_OFF) {
				lost = true;
				return false;
			}
		}
		return true;
	}
};

uint32_t awRead(void *ctx, uint32_t off)
{
	AwBus &bus = *static_cast<AwBus *>(ctx);
	return bus.running() ? read32(&bus.engine, off) : UINT32_MAX;
}

void awWrite(void *ctx, uint32_t off, uint32_t value)
{
	AwBus &bus = *static_cast<AwBus *>(ctx);
	if (bus.running())
		writeAW(&bus.engine, off, value);
}

int useHaptics(const hes_aw_schedule *request)
{
	AwBus bus;
	for (size_t i = 0; i < sizeof(kAwClocks) / sizeof(kAwClocks[0]); ++i) {
		if (!mapWindow(bus.gates[i], HES_AUDIO_GCC_BASE + kAwClocks[i], 4))
			return 5;
	}
	if (!bus.running()) {
		printf("HES AUDIO: AW SE skipped (GCC clock off)\n");
		return 5;
	}
	// Even chip ID reads require SE commands to send the register selector.
	if (!mapWindow(bus.engine, HES_AW_SE_BASE, HES_AUDIO_SE_SIZE, true)) {
		printf("HES AUDIO: AW SE map failed\n");
		return 5;
	}
	if (!hes_geni_is_i2c(awRead(&bus, GENI_FW_REVISION_RO))) {
		printf("HES AUDIO: AW SE not in I2C mode\n");
		return 5;
	}
	const hes_geni_i2c io = { HES_AW_BUS, &bus, awRead, awWrite, delayUs, nowUs };
	if (request) {
		const auto rc = hes_geni_aw_play(&io, request->channel_mask, request->waveform_id,
		                                 request->wave.gain, request->wave.duration_ms);
		return rc == HES_GENI_DONE && !bus.lost ? 0 : 5;
	}
	const uint32_t addresses[] = { HES_AW_RIGHT_ADDR, HES_AW_LEFT_ADDR };
	uint32_t target = 0;
	for (uint32_t addr : addresses) {
		uint16_t id = 0;
		const auto rc = hes_geni_aw_chip_id(&io, addr, &id);
		const bool match = rc == HES_GENI_DONE && hes_aw8693x_chip_id_valid(id);
		printf("HES AUDIO: AW@%02x id=%04x match=%d rc=%d\n", addr,
		       static_cast<unsigned>(id), match ? 1 : 0, static_cast<int>(rc));
		if (rc != HES_GENI_DONE && rc != HES_GENI_NACK)
			return 5;
		if (match && !target)
			target = addr;
	}
	if (haptics == 2 && target) {
		const auto rc = hes_geni_aw_buzz(&io, target);
		printf("HES AUDIO: AW@%02x buzz rc=%d\n", target, static_cast<int>(rc));
	}
	return 0;
}

void worker(void *, wait_result_t)
{
	for (unsigned i = 0; i < 200 && !hes_display_first_flip_seen(); ++i)
		IOSleep(50);
	if (probe == 1)
		census();
	if (haptics == 1 || haptics == 2)
		useHaptics(nullptr);
	if (haptics == 3)
		__atomic_store_n(&triggerReady, 1U, __ATOMIC_RELEASE);
	thread_terminate(current_thread());
}
} // namespace

extern "C" bool hes_lpass_swr_clocks_running(uint32_t base)
{
	return __atomic_load_n(&lpassConfigured, __ATOMIC_ACQUIRE) &&
	       hes_lpass_link_running(&lpassClocks, base, readLpassCbcr, nullptr);
}

extern "C" int hes_haptics_trigger(uint32_t channel_mask, uint8_t waveform_id, uint8_t gain,
                                    uint32_t duration_ms)
{
	hes_aw_schedule request;
	if (!hes_aw8693x_schedule(channel_mask, waveform_id, gain, duration_ms, &request))
		return 22; // EINVAL, before mapping even the GCC
	if (!__atomic_load_n(&triggerReady, __ATOMIC_ACQUIRE))
		return 1; // EPERM
	if (__atomic_exchange_n(&triggerBusy, 1U, __ATOMIC_ACQUIRE))
		return 16; // EBUSY
	const int rc = useHaptics(&request);
	__atomic_store_n(&triggerBusy, 0U, __ATOMIC_RELEASE);
	return rc;
}

extern "C" void baldur_audio_start(void)
{
	if (__atomic_exchange_n(&started, 1U, __ATOMIC_ACQ_REL))
		return;
	(void)PE_parse_boot_argn("hes-audio-probe", &probe, sizeof(probe));
	(void)PE_parse_boot_argn("hes-haptics", &haptics, sizeof(haptics));
	if (probe != 1 && haptics != 1 && haptics != 2 && haptics != 3)
		return;
	if (probe == 1) {
		lpassClocks.aon_cbcr = cbcrArg("hes-lpass-aon-cbcr");
		lpassClocks.core_cbcr = cbcrArg("hes-lpass-core-cbcr");
		lpassClocks.swr_rx_cbcr = cbcrArg("hes-swr-rx-cbcr");
		lpassClocks.swr_tx_cbcr = cbcrArg("hes-swr-tx-cbcr");
		__atomic_store_n(&lpassConfigured, 1U, __ATOMIC_RELEASE);
	}
	thread_t thread = THREAD_NULL;
	if (kernel_thread_start(&worker, nullptr, &thread) == KERN_SUCCESS)
		thread_deallocate(thread);
	else
		printf("HES AUDIO: worker start failed\n");
}
