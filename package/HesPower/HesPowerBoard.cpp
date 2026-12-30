// SPDX-License-Identifier: BSD-2-Clause-Patent
#include <IOKit/IODeviceMemory.h>
#include <IOKit/IOLib.h>
#include <kern/clock.h>
#include <kern/sched_prim.h>
#include <kern/thread.h>
#include <mach/mach_time.h>
#include <pexpert/pexpert.h>
#include <stdint.h>

#include "HesSoccpGlink.h"
#include "HesFanProto.h"

extern "C" {
bool hes_display_first_flip_seen(void);
bool hes_panel_dark_get(void);
void baldur_platform_ipc_start(void);
int baldur_power_source_state(void);
int32_t baldur_cpu_temp_dc(void);
uint32_t baldur_cpu_thermal_tier(void);
int baldur_power_mode_get(void);
}

void hes_battery_publish(const hes_battery &, const hes_usb_input *);

namespace {
uint32_t started, level = 1;
int source = -1;
int32_t temperature = -1000;
hes_battery_format format;
hes_fan_state fan;

struct Window {
	IOMemoryMap *map;
	volatile uint32_t *words;
};

Window tm, smem, ipcc, mutex3;

bool mapWindow(Window &w, uint64_t pa, uint64_t len, IOOptionBits options = kIOMapInhibitCache)
{
	constexpr uint64_t mask = 0x3FFFULL;
	const uint64_t skew = pa & mask;
	const uint64_t size = (skew + len + mask) & ~mask;
	IODeviceMemory *mem = IODeviceMemory::withRange(pa & ~mask, size);
	w.map = mem ? mem->map(kIOMapAnywhere | options) : nullptr;
	OSSafeReleaseNULL(mem);
	if (!w.map || w.map->getLength() < size) {
		OSSafeReleaseNULL(w.map);
		return false;
	}
	w.words = reinterpret_cast<volatile uint32_t *>(w.map->getVirtualAddress() + skew);
	return true;
}

uint64_t nowMs()
{
	uint64_t ns = 0;
	absolutetime_to_nanoseconds(mach_absolute_time(), &ns);
	return ns / 1000000ULL;
}

void sweep(bool report)
{
	const uint64_t start = nowMs();
	const volatile uint32_t *regs = tm.words;
	uint32_t valid = 0;
	int32_t hottest = INT32_MIN;
	int bank = -1, sensor = -1;
	for (unsigned b = 0; b < HES_TSENS_BANK_COUNT; ++b) {
		for (unsigned s = 0; s < hes_tsens_banks[b].sensors; ++s) {
			uint32_t addr;
			if (!regs || !hes_tsens_status_address(b, s, &addr))
				continue;
			const uint32_t status = regs[(addr - hes_tsens_banks[0].tm_base) / 4];
			__asm__ volatile("dsb ld" ::: "memory");
			int32_t mc;
			if (!hes_tsens_status_to_mc(status, &mc))
				continue;
			++valid;
			if (mc > hottest) {
				hottest = mc;
				bank = static_cast<int>(b);
				sensor = static_cast<int>(s);
			}
		}
	}
	const bool complete = valid == HES_TSENS_SENSOR_COUNT;
	const hes_fan_thermal sample = {
		complete ? HES_FAN_SENSOR_OK : HES_FAN_SENSOR_ERROR, hottest, start
	};
	// Keep hysteresis and missing-tach fault state. There is no actuator path.
	const uint32_t duty = hes_fan_step(&fan, nowMs(), &sample, nullptr);
	__atomic_store_n(&temperature, fan.thermal_fault ? -1000 : hottest / 100, __ATOMIC_RELEASE);
	if (report)
		printf("HES POWER: TSENS valid=%u/%u hottest_mC=%d bank=%d sensor=%d dark=%d "
		       "fan_shadow=%u%% thermal_fault=%d tach=%u\n", valid, HES_TSENS_SENSOR_COUNT,
		       hottest, bank, sensor, hes_panel_dark_get() ? 1 : 0, duty,
		       fan.thermal_fault ? 1 : 0, static_cast<unsigned>(fan.tach_status));
}

void battery(const hes_power_poll &poll)
{
	const int32_t *v = poll.raw;
	const bool placeholder = hes_power_is_placeholder_gauge(&poll);
	printf("HES POWER: BATTMGR raw (unscaled) status=%d present=%d cap=%d mv=%d ma=%d "
	       "temp=%d usb_online=%d usb_mv=%d usb_ma=%d placeholder=%d\n",
	       v[HES_BAT_STATUS], v[HES_BAT_PRESENT], v[HES_BAT_CAPACITY], v[HES_BAT_VOLTAGE],
	       v[HES_BAT_CURRENT], v[HES_BAT_TEMP], v[HES_USB_ONLINE], v[HES_USB_VOLTAGE],
	       v[HES_USB_CURRENT], placeholder ? 1 : 0);
	hes_usb_input usb;
	const bool usbOK = hes_power_read_usb(&poll, &usb) &&
	    (usb.online || v[HES_BAT_STATUS] != HES_BAT_CHARGING);
	__atomic_store_n(&source, usbOK ? (usb.online ? 1 : 0) : -1, __ATOMIC_RELEASE);
	static bool placeholderLogged = false;
	if (level == 3 && placeholder) {
		if (!placeholderLogged) {
			placeholderLogged = true;
			printf("HES POWER: placeholder gauge (cap=5000 temp=2700); suppressing fake 50%% publication\n");
		}
		return;
	}
	hes_battery bat;
	if (level == 3 && hes_power_read_battery(&poll, &format, &bat))
		hes_battery_publish(bat, usbOK ? &usb : nullptr);
}

void worker(void *, wait_result_t)
{
	while (!hes_display_first_flip_seen())
		IOSleep(50);
	// One contiguous read-only TM mapping avoids overlapping VM16K windows.
	const uint32_t first = hes_tsens_banks[0].tm_base;
	const uint32_t last = hes_tsens_banks[HES_TSENS_BANK_COUNT - 1].tm_base;
	if (!mapWindow(tm, first, last - first + HES_TSENS_REGION_SIZE, kIOMapInhibitCache | kIOMapReadOnly))
		printf("HES POWER: TSENS mapping failed\n");
	sweep(true);
	bool active = level >= 2 && mapWindow(smem, 0x81D00000ULL, HES_SMEM_BYTES, kIOMapWriteCombineCache) &&
	    mapWindow(ipcc, HES_SOCCP_IPCC_BASE, 0x1000) && mapWindow(mutex3, 0x01F43000ULL, 4);
	bool initialized = false;
	uint64_t next = nowMs() + 10000, retry = 0, expiry = 0;
	unsigned scans = 1;
	unsigned reports = 0;
	if (level >= 2 && !active)
		printf("HES POWER: SOCCP mapping failed\n");
	for (;;) {
		const uint64_t now = nowMs();
		if (now >= next) {
			sweep(scans++ % 6 == 0);
			next = now + 10000;
		}
		if (active && !initialized && now >= retry) {
			initialized = hes_soccp_init(smem.words, HES_SMEM_BYTES, ipcc.words, mutex3.words);
			if (initialized || !retry)
				printf("HES POWER: SOCCP %s %s\n", HES_PMIC_GLINK_CHANNEL,
				       initialized ? "negotiating" : "waiting for SMEM");
			retry = now + 1000;
		}
		if (active && initialized) {
			hes_power_poll poll = {};
			const auto rc = hes_soccp_poll(now, &poll);
			if (reports++ % 1500 == 0 || rc == HES_SOCCP_LOST)
				printf("HES POWER: SOCCP state=%d (0 waiting, 1 ready, 2 sample, 3 lost)\n",
				       static_cast<int>(rc));
			if (rc == HES_SOCCP_SAMPLE) {
				battery(poll);
				expiry = now + 15000;
			} else if (rc == HES_SOCCP_ERROR || rc == HES_SOCCP_LOST || (expiry && now >= expiry)) {
				__atomic_store_n(&source, -1, __ATOMIC_RELEASE);
				expiry = 0;
				if (rc == HES_SOCCP_ERROR) {
					printf("HES POWER: corrupt SOCCP link, stopping IPC\n");
					active = false;
				}
			}
		}
		IOSleep(active ? (initialized ? 20 : 1000) : 10000);
	}
}
} // namespace

extern "C" void baldur_platform_ipc_start(void)
{
	if (__atomic_exchange_n(&started, 1U, __ATOMIC_ACQ_REL))
		return;
	(void)PE_parse_boot_argn("hes-power", &level, sizeof(level));
	if (!level || level > 3)
		return;
	if (level == 3) {
		uint32_t pol = 0;
		(void)PE_parse_boot_argn("hes-batt-cap-div", &format.units_per_percent, sizeof(uint32_t));
		(void)PE_parse_boot_argn("hes-batt-temp-div", &format.units_per_c, sizeof(uint32_t));
		(void)PE_parse_boot_argn("hes-batt-ma-div", &format.units_per_ma, sizeof(uint32_t));
		(void)PE_parse_boot_argn("hes-batt-pol", &pol, sizeof(pol));
		if (pol == HES_POSITIVE_CHARGES || pol == HES_NEGATIVE_CHARGES)
			format.polarity = static_cast<hes_current_polarity>(pol);
		printf("HES POWER: cap-div=%u temp-div=%u ma-div=%u pol=%u (zero disables publication)\n",
		       format.units_per_percent, format.units_per_c, format.units_per_ma,
		       static_cast<unsigned>(format.polarity));
	}
	thread_t thread = THREAD_NULL;
	if (kernel_thread_start(&worker, nullptr, &thread) == KERN_SUCCESS)
		thread_deallocate(thread);
	else
		printf("HES POWER: worker start failed\n");
}

extern "C" int baldur_power_source_state(void)
{
	return __atomic_load_n(&source, __ATOMIC_ACQUIRE);
}

extern "C" int32_t baldur_cpu_temp_dc(void)
{
	return __atomic_load_n(&temperature, __ATOMIC_ACQUIRE);
}

extern "C" uint32_t baldur_cpu_thermal_tier(void)
{
	// Provisional SM8850P governor trips, using full-sweep maximum as proxy.
	const int32_t dc = baldur_cpu_temp_dc();
	return dc == -1000 ? 0xffU : dc >= 1200 ? 3U : dc >= 1150 ? 2U : dc >= 1100 ? 1U : 0U;
}

extern "C" int baldur_power_mode_get(void)
{
	return 0; // Normal mode. No policy controls in this build.
}
