// SPDX-License-Identifier: BSD-2-Clause-Patent
#include <IOKit/IODeviceMemory.h>
#include <IOKit/IOLib.h>
#include <kern/clock.h>
#include <mach/mach_time.h>
#include <pexpert/pexpert.h>

#include "ArmCpuSleep.h"
#include "HesPowerProto.h"
#include "HesSleepProto.h"
#include "HesSpmiHw.h"

static_assert(sizeof(struct armcpu_sleep_board) == 56, "ArmCpu sleep board ABI");
static_assert(HES_SLEEP_KAANAPALI_SS3 == ARMCPU_KAANAPALI_SS3, "SS3 state mismatch");

extern "C" {
int armcpu_sleep_register(const struct armcpu_sleep_board *board) __attribute__((weak_import));
int armcpu_sleep_register_poll(int (*poll_wake)(void), uint32_t poll_ms) __attribute__((weak_import));
int baldur_spmi_read8(uint32_t bus, uint32_t ppid, uint8_t reg, uint8_t *val) __attribute__((weak_import));
int32_t baldur_cpu_temp_dc(void) __attribute__((weak_import));
void hes_sleep_board_start(void);
}

namespace {
constexpr uint64_t kVolUpIo = 0x0F100000ULL + 101U * 0x1000U + 4U;
constexpr uint32_t kTlmmSummary = 240U;
constexpr uint32_t kPollMs = 50U;
constexpr uint64_t kMinSampleNs = 10000000ULL;
uint32_t started;

struct Window {
	IOMemoryMap *map;
	const volatile uint32_t *words;
};
Window volUp, tsens;
bool ponReady;

// ArmCpu serializes the callbacks on the boot core with interrupts masked.
struct SleepState {
	hes_sleep_keys keys;
	uint64_t lastSampleNs;
	bool prepared;
	bool refuse;
};
SleepState sleepState;

bool mapReadOnly(Window &window, uint64_t pa, uint64_t length)
{
	constexpr uint64_t mask = 0x3FFFULL; // VM16K
	const uint64_t offset = pa & mask;
	const uint64_t size = (offset + length + mask) & ~mask;
	IODeviceMemory *mem = IODeviceMemory::withRange(pa & ~mask, size);
	window.map = mem ? mem->map(kIOMapAnywhere | kIOMapInhibitCache | kIOMapReadOnly) : nullptr;
	OSSafeReleaseNULL(mem);
	if (!window.map || window.map->getLength() < size || !window.map->getVirtualAddress())
		return false;
	window.words = reinterpret_cast<const volatile uint32_t *>(window.map->getVirtualAddress() + offset);
	return true;
}

uint32_t read32(const volatile uint32_t *addr)
{
	// Non-writeback access for Gunyah Stage-2 ESR_EL2.ISV.
	uint32_t value;
	__asm__ volatile("ldr %w0, [%1]" : "=r"(value) : "r"(addr) : "memory");
	__asm__ volatile("dsb ld" ::: "memory");
	return value;
}

bool thermalOk()
{
	// The worker publishes -1000 on an incomplete or faulted sweep.
	if (!baldur_cpu_temp_dc || !hes_sleep_thermal_ok(baldur_cpu_temp_dc(), false))
		return false;
	// The worker cannot refresh its cache while asleep. Check every live
	// sensor and fail closed on a persistent invalid status or hot reading.
	for (uint32_t bank = 0; bank < HES_TSENS_BANK_COUNT; ++bank) {
		for (uint32_t sensor = 0; sensor < hes_tsens_banks[bank].sensors; ++sensor) {
			uint32_t pa;
			if (!hes_tsens_status_address(bank, sensor, &pa))
				return false;
			const uint32_t index = (pa - hes_tsens_banks[0].tm_base) / 4U;
			int32_t mc;
			bool ok = hes_tsens_status_to_mc(read32(tsens.words + index), &mc);
			for (unsigned retry = 0; !ok && retry < 5U; ++retry) {
				IODelay(10);
				ok = hes_tsens_status_to_mc(read32(tsens.words + index), &mc);
			}
			if (!ok || !hes_sleep_thermal_ok(mc / 100, false))
				return false;
		}
	}
	return true;
}

bool readPon(uint8_t *value)
{
	return baldur_spmi_read8 &&
	       baldur_spmi_read8(HES_SPMI_PON_BUS, HES_SPMI_PON_PPID, HES_PMIC_REG_INT_RT_STS, value) == 0;
}

bool sampleKeys()
{
	uint8_t pon = 0;
	const bool valid = ponReady && readPon(&pon);
	const uint32_t gpio = read32(volUp.words);
	absolutetime_to_nanoseconds(mach_absolute_time(), &sleepState.lastSampleNs);
	return hes_sleep_keys_sample(&sleepState.keys, pon, valid, HES_SPMI_PON_RT_KPDPWR, gpio) != 0;
}

void prepare()
{
	sleepState = {};
	sleepState.prepared = true;
	// The ABI has no veto return. Latch a refusal for the first IRQ or poll.
	sleepState.refuse = !thermalOk();
	if (!sleepState.refuse)
		(void)sampleKeys();
}

void restore()
{
	sleepState = {};
}

int poll_wake()
{
	// A thermal wake must never wait for the key debounce interval.
	if (!sleepState.prepared || sleepState.refuse || !thermalOk())
		return 1;
	// A pending summary and the CNTV poll can arrive in the same iteration.
	// Do not count them as two samples of one bouncing key.
	uint64_t nowNs;
	absolutetime_to_nanoseconds(mach_absolute_time(), &nowNs);
	return nowNs - sleepState.lastSampleNs >= kMinSampleNs && sampleKeys();
}

int should_wake(uint32_t intid)
{
	// ArmCpu keeps only SPIs already enabled at entry. A shared TLMM
	// summary alone is insufficient evidence of a new key press.
	return sleepState.prepared && intid == kTlmmSummary && poll_wake();
}

const uint32_t wakeSpis[] = { kTlmmSummary };
const armcpu_sleep_board board = {
	&prepare, &should_wake, &restore, wakeSpis, 1U,
	nullptr, 0U // No watchdog tick. ArmCpu owns the SS3 decision and CNTV.
};
} // namespace

extern "C" void hes_sleep_board_start(void)
{
	if (__atomic_exchange_n(&started, 1U, __ATOMIC_ACQ_REL))
		return;
	uint32_t enabled = 0;
	if (!PE_parse_boot_argn("hes-sleep", &enabled, sizeof(enabled)) || enabled != 1U)
		return;
	if (!armcpu_sleep_register || !armcpu_sleep_register_poll || !baldur_cpu_temp_dc) {
		printf("HES SLEEP: missing sleep or temperature provider\n");
		return;
	}

	const uint32_t first = hes_tsens_banks[0].tm_base;
	const uint32_t last = hes_tsens_banks[HES_TSENS_BANK_COUNT - 1U].tm_base;
	if (mapReadOnly(volUp, kVolUpIo, sizeof(uint32_t)) &&
	    mapReadOnly(tsens, first, last - first + HES_TSENS_REGION_SIZE)) {
		// Resolve the PON channel and any lazy SPMI mappings in thread context.
		uint8_t pon;
		ponReady = readPon(&pon);
		// Publish the poll first so a board is never armed without its timer.
		if (armcpu_sleep_register_poll(&poll_wake, kPollMs) == 0) {
			if (armcpu_sleep_register(&board) == 0) {
				printf("HES SLEEP: registered (pon=%d poll=%ums)\n", ponReady ? 1 : 0, kPollMs);
				return;
			}
			(void)armcpu_sleep_register_poll(nullptr, 0U);
		}
	}
	OSSafeReleaseNULL(tsens.map);
	OSSafeReleaseNULL(volUp.map);
	printf("HES SLEEP: mapping or ArmCpu registration failed\n");
}
