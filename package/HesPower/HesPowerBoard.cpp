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
#include "HesSpmiHw.h"
#include "HesSpmiProto.h"

extern "C" {
bool hes_display_first_flip_seen(void);
bool hes_panel_dark_get(void);
int baldur_spmi_read8(uint32_t bus, uint32_t ppid, uint8_t reg, uint8_t *val_out) __attribute__((weak_import));
int baldur_spmi_write8(uint32_t bus, uint32_t ppid, uint8_t reg, uint8_t val) __attribute__((weak_import));
int hes_spmi_channel_info(uint32_t bus, uint32_t ppid, uint32_t *apid_out, uint32_t *owner_out) __attribute__((weak_import));
void baldur_platform_ipc_start(void);
int baldur_power_source_state(void);
int32_t baldur_cpu_temp_dc(void);
uint32_t baldur_cpu_thermal_tier(void);
int baldur_power_mode_get(void);
}

void hes_battery_publish(const hes_battery &, const hes_usb_input *);

namespace {
uint32_t started, level = 1;
uint32_t fanLevel = 0;
uint32_t fanPpr = 2;
uint32_t fanTestPct = 0;
int source = -1;
int32_t temperature = -1000;
hes_battery_format format;
hes_fan_state fan;

struct FanHw {
	bool ready;
	bool pinmuxDone;
	uint8_t pwmType;
	uint8_t pwmSub;
	uint32_t appliedDuty;
	bool appliedPower;
};
FanHw fanHw;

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

uint32_t readMmio32(const volatile uint32_t *addr)
{
	uint32_t v = 0U;
#if defined(__aarch64__)
	// Explicit non-writeback load so Gunyah Stage-2 sets ESR_EL2.ISV=1.
	__asm__ volatile("ldr %w0, [%1]" : "=r"(v) : "r"(addr) : "memory");
	__asm__ volatile("dsb ld" ::: "memory");
#else
	v = *addr;
#endif
	return v;
}

uint64_t nowMs()
{
	uint64_t ns = 0;
	absolutetime_to_nanoseconds(mach_absolute_time(), &ns);
	return ns / 1000000ULL;
}

bool spmiWriteSeq(uint32_t bus, uint32_t ppid, const hes_spmi_reg_write *seq, size_t count)
{
	if (!baldur_spmi_write8 || !seq)
		return false;
	for (size_t i = 0; i < count; ++i) {
		const int rc = baldur_spmi_write8(bus, ppid, seq[i].reg, seq[i].value);
		if (rc != 0) {
			printf("HES POWER: fan write b%u:0x%03x reg=0x%02x val=0x%02x failed rc=%d\n",
			       bus, ppid, seq[i].reg, seq[i].value, rc);
			return false;
		}
	}
	return true;
}

uint32_t sampleFgEdges(uint32_t windowMs, uint64_t *endMsOut)
{
	if (!baldur_spmi_read8) {
		if (endMsOut)
			*endMsOut = nowMs();
		return 0U;
	}
	const uint64_t start = nowMs();
	uint32_t edges = 0U;
	uint8_t sts = 0U;
	bool havePrev = false;
	bool prevHigh = false;
	while (nowMs() - start < windowMs) {
		if (baldur_spmi_read8(HES_FAN_FG_GPIO_BUS, HES_FAN_FG_GPIO_PPID,
		                      HES_PMIC_REG_STATUS1, &sts) == 0) {
			const bool high = hes_pmic_gpio_input_high(sts);
			if (havePrev && !prevHigh && high)
				++edges;
			prevHigh = high;
			havePrev = true;
		}
		IODelay(250);
	}
	if (endMsOut)
		*endMsOut = nowMs();
	return edges;
}

bool dumpFanPeriph(const char *label, uint32_t bus, uint32_t ppid, uint8_t *typeOut,
                   uint8_t *subOut, uint32_t *ownerOut)
{
	if (!baldur_spmi_read8 || !hes_spmi_channel_info) {
		printf("HES POWER: fan-census %s skipped: SPMI unavailable\n", label);
		return false;
	}
	uint32_t apid = 0U, owner = 0xFFU;
	const int crc = hes_spmi_channel_info(bus, ppid, &apid, &owner);
	if (crc != 0) {
		printf("HES POWER: fan-census %s b%u:0x%03x missing rc=%d\n", label, bus, ppid, crc);
		return false;
	}
	uint8_t type = 0U, sub = 0U, sts = 0U, regs[8] = {};
	const int rt = baldur_spmi_read8(bus, ppid, HES_PMIC_REG_PERPH_TYPE, &type);
	const int rs = baldur_spmi_read8(bus, ppid, HES_PMIC_REG_PERPH_SUBTYPE, &sub);
	const int rst = baldur_spmi_read8(bus, ppid, HES_PMIC_REG_STATUS1, &sts);
	for (uint8_t i = 0; i < 8; ++i)
		(void)baldur_spmi_read8(bus, ppid, static_cast<uint8_t>(0x40U + i), &regs[i]);
	printf("HES POWER: fan-census %s b%u:0x%03x apid=%u owner=%u type=%02x sub=%02x st=%02x "
	       "r40=%02x %02x %02x %02x %02x %02x %02x %02x rc=%d/%d/%d\n",
	       label, bus, ppid, apid, owner, type, sub, sts,
	       regs[0], regs[1], regs[2], regs[3], regs[4], regs[5], regs[6], regs[7],
	       rt, rs, rst);
	if (typeOut)
		*typeOut = type;
	if (subOut)
		*subOut = sub;
	if (ownerOut)
		*ownerOut = owner;
	return rt == 0 && rs == 0 && rst == 0;
}

void initFanHardware()
{
	if (fanLevel == 0U)
		return;
	if (!baldur_spmi_read8 || !hes_spmi_channel_info) {
		printf("HES POWER: hes-fan=%u requested but SPMI bus unavailable (shadow only)\n", fanLevel);
		return;
	}

	uint8_t pwmType = 0U, pwmSub = 0U, pwmGType = 0U, pwmGSub = 0U;
	uint8_t fgType = 0U, fgSub = 0U, pwrType = 0U, pwrSub = 0U;
	uint32_t pwmOwner = 0xFFU, pwmGOwner = 0xFFU, fgOwner = 0xFFU, pwrOwner = 0xFFU;

	const bool okPwm = dumpFanPeriph("PWM", HES_FAN_PWM_BUS, HES_FAN_PWM_PPID, &pwmType, &pwmSub, &pwmOwner);
	const bool okPwmG = dumpFanPeriph("PWM_GPIO9", HES_FAN_PWM_GPIO_BUS, HES_FAN_PWM_GPIO_PPID, &pwmGType, &pwmGSub, &pwmGOwner);
	const bool okFg = dumpFanPeriph("FG_GPIO10", HES_FAN_FG_GPIO_BUS, HES_FAN_FG_GPIO_PPID, &fgType, &fgSub, &fgOwner);
	const bool okPwr = dumpFanPeriph("PWR_GPIO11", HES_FAN_PWR_GPIO_BUS, HES_FAN_PWR_GPIO_PPID, &pwrType, &pwrSub, &pwrOwner);

	if (fanLevel == 1U) {
		uint64_t endMs = 0U;
		const uint32_t edges = okFg ? sampleFgEdges(200U, &endMs) : 0U;
		printf("HES POWER: fan-census passive FG edges=%u in 200 ms (read-only, zero writes)\n", edges);
		return;
	}

	if (!baldur_spmi_write8) {
		printf("HES POWER: fan active disabled: SPMI write unavailable (shadow only)\n");
		return;
	}
	if (!okPwm || !okPwmG || !okFg || !okPwr) {
		printf("HES POWER: fan active disabled: census incomplete (shadow only)\n");
		return;
	}
	if (!hes_pmic_pwm_is_valid(pwmType, pwmSub) ||
	    !hes_pmic_gpio_is_valid(pwmGType, pwmGSub) ||
	    !hes_pmic_gpio_is_valid(fgType, fgSub) ||
	    !hes_pmic_gpio_is_valid(pwrType, pwrSub)) {
		printf("HES POWER: fan active disabled: unexpected peripheral type/subtype (shadow only)\n");
		return;
	}
	if (pwmOwner != HES_SPMI_OWNER_EE0 || pwmGOwner != HES_SPMI_OWNER_EE0 ||
	    pwrOwner != HES_SPMI_OWNER_EE0) {
		printf("HES POWER: fan active disabled: non-EE0 owner pwm=%u gpio9=%u gpio11=%u (shadow only)\n",
		       pwmOwner, pwmGOwner, pwrOwner);
		return;
	}

	fanHw.ready = true;
	fanHw.pwmType = pwmType;
	fanHw.pwmSub = pwmSub;
	fanHw.appliedDuty = 0xFFFFFFFFU;
	fanHw.appliedPower = false;
	printf("HES POWER: fan active armed (ppr=%u test_pct=%u pwm=%02x/%02x)\n",
	       fanPpr, fanTestPct, pwmType, pwmSub);
}

void applyFanDuty(uint32_t dutyPct)
{
	if (!fanHw.ready)
		return;
	if (!fanHw.pinmuxDone) {
		hes_spmi_reg_write mux[6];
		const size_t n = hes_pmic_gpio_build_alt_func(1U, 2U, 2U, mux, 6U);
		if (n == 0U || !spmiWriteSeq(HES_FAN_PWM_GPIO_BUS, HES_FAN_PWM_GPIO_PPID, mux, n)) {
			fanHw.ready = false;
			printf("HES POWER: fan PWM_GPIO9 mux failed; reverting to shadow\n");
			return;
		}
		fanHw.pinmuxDone = true;
	}

	const bool wantPower = (dutyPct > 0U);
	if (dutyPct != fanHw.appliedDuty) {
		hes_spmi_reg_write pwmSeq[7];
		const size_t n = hes_pmic_pwm_build_25khz(fanHw.pwmType, fanHw.pwmSub, dutyPct, pwmSeq, 7U);
		if (n == 0U || !spmiWriteSeq(HES_FAN_PWM_BUS, HES_FAN_PWM_PPID, pwmSeq, n)) {
			fanHw.ready = false;
			printf("HES POWER: fan PWM update failed; reverting to shadow\n");
			return;
		}
		fanHw.appliedDuty = dutyPct;
	}

	if (wantPower != fanHw.appliedPower) {
		hes_spmi_reg_write pwrSeq[6];
		const size_t n = hes_pmic_gpio_build_output(1U, 2U, wantPower, pwrSeq, 6U);
		if (n == 0U || !spmiWriteSeq(HES_FAN_PWR_GPIO_BUS, HES_FAN_PWR_GPIO_PPID, pwrSeq, n)) {
			fanHw.ready = false;
			printf("HES POWER: fan PWR_GPIO11 update failed; reverting to shadow\n");
			return;
		}
		fanHw.appliedPower = wantPower;
	}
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
			const uint32_t status = readMmio32(&regs[(addr - hes_tsens_banks[0].tm_base) / 4]);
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

	uint32_t edges = 0U;
	hes_fan_tach tachSample = {};
	const hes_fan_tach *tachPtr = nullptr;
	if (fanHw.ready && fan.duty_pct > 0U && fanPpr > 0U) {
		uint64_t endMs = 0U;
		edges = sampleFgEdges(250U, &endMs);
		tachSample = { edges, 250U, fanPpr, endMs };
		tachPtr = &tachSample;
	}

	const uint32_t prevDuty = fan.duty_pct;
	uint32_t duty = hes_fan_step(&fan, nowMs(), &sample, tachPtr);
	if (fanHw.ready && fanTestPct >= HES_FAN_PWM_MIN_PCT && fanTestPct <= HES_FAN_PWM_MAX_PCT &&
	    duty < fanTestPct)
		duty = fanTestPct;
	if (fanHw.ready)
		applyFanDuty(duty);

	__atomic_store_n(&temperature, fan.thermal_fault ? -1000 : hottest / 100, __ATOMIC_RELEASE);
	if (report || (fanHw.ready && duty != prevDuty))
		printf("HES POWER: TSENS valid=%u/%u hottest_mC=%d bank=%d sensor=%d dark=%d "
		       "fan_%s=%u%% thermal_fault=%d tach=%u edges=%u rpm=%u\n", valid, HES_TSENS_SENSOR_COUNT,
		       hottest, bank, sensor, hes_panel_dark_get() ? 1 : 0,
		       fanHw.ready ? "active" : "shadow", duty,
		       fan.thermal_fault ? 1 : 0, static_cast<unsigned>(fan.tach_status),
		       edges, fan.rpm);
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
	initFanHardware();
	sweep(true);
	bool active = level >= 2 && mapWindow(smem, 0x81D00000ULL, HES_SMEM_BYTES, kIOMapWriteCombineCache) &&
	    mapWindow(ipcc, HES_SOCCP_IPCC_BASE, 0x1000) && mapWindow(mutex3, 0x01F43000ULL, 4);
	bool initialized = false;
	const uint64_t sweepMs = fanHw.ready ? 2000ULL : 10000ULL;
	const unsigned reportEvery = fanHw.ready ? 5U : 6U;
	uint64_t next = nowMs() + sweepMs, retry = 0, expiry = 0;
	unsigned scans = 1;
	unsigned reports = 0;
	if (level >= 2 && !active)
		printf("HES POWER: SOCCP mapping failed\n");
	for (;;) {
		const uint64_t now = nowMs();
		if (now >= next) {
			sweep(scans++ % reportEvery == 0);
			next = now + sweepMs;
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
		IOSleep(active ? (initialized ? 20 : 1000) : static_cast<uint32_t>(sweepMs));
	}
}
} // namespace

extern "C" void baldur_platform_ipc_start(void)
{
	if (__atomic_exchange_n(&started, 1U, __ATOMIC_ACQ_REL))
		return;
	(void)PE_parse_boot_argn("hes-power", &level, sizeof(level));
	(void)PE_parse_boot_argn("hes-fan", &fanLevel, sizeof(fanLevel));
	(void)PE_parse_boot_argn("hes-fan-ppr", &fanPpr, sizeof(fanPpr));
	(void)PE_parse_boot_argn("hes-fan-test-pct", &fanTestPct, sizeof(fanTestPct));
	if (fanLevel > 2U)
		fanLevel = 0U;
	if (fanPpr == 0U || fanPpr > 16U)
		fanPpr = 2U;
	if (fanTestPct > 100U)
		fanTestPct = 0U;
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
