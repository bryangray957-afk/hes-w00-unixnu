// SPDX-License-Identifier: BSD-2-Clause-Patent
#include <IOKit/IODeviceMemory.h>
#include <IOKit/IOLib.h>
#include <IOKit/IOLocks.h>
#include <kern/clock.h>
#include <kern/sched_prim.h>
#include <kern/thread.h>
#include <mach/mach_time.h>
#include <pexpert/pexpert.h>
#include <stdint.h>
#include <string.h>

#include "HesSoccpGlink.h"
#include "HesBatteryOcv.h"
#include "HesFanProto.h"
#include "HesFanHwProto.h"
#include "HesFanTrialProto.h"
#include "HesFanTach.h"
#include "HesUpstreamFanTrial.h"
#include "HesFanAutomatic.h"
#include "HesSpmiHw.h"
#include "HesSpmiProto.h"

extern "C" {
bool hes_display_first_flip_seen(void);
bool hes_panel_dark_get(void);
int baldur_spmi_read8(uint32_t bus, uint32_t ppid, uint8_t reg, uint8_t *val_out) __attribute__((weak_import));
int baldur_spmi_write8(uint32_t bus, uint32_t ppid, uint8_t reg, uint8_t val) __attribute__((weak_import));
int baldur_spmi_write16le(uint32_t bus, uint32_t ppid, uint8_t reg, uint16_t val) __attribute__((weak_import));
int hes_spmi_channel_info(uint32_t bus, uint32_t ppid, uint32_t *apid_out, uint32_t *owner_out) __attribute__((weak_import));
void baldur_platform_ipc_start(void);
void hes_sleep_board_start(void);
int baldur_power_source_state(void);
int32_t baldur_cpu_temp_dc(void);
uint32_t baldur_cpu_thermal_tier(void);
int baldur_power_mode_get(void);
int hes_soccp_usb_register(uint32_t owner, void (*on_state)(void *, bool),
                           void (*on_rx)(void *, const uint8_t *, uint32_t), void *ctx);
int hes_soccp_usb_send(const void *data, uint32_t len);
bool hes_soccp_usb_is_up(void);
bool hes_power_usb_vbus_sample(bool *online_out, uint32_t *mv_out, uint32_t *ma_out);
}

void hes_battery_publish(const hes_battery &, const hes_usb_input *);
void hes_battery_invalidate(const hes_usb_input *);

namespace {
uint32_t started, level = 1;
uint32_t battOcv = 0;
uint32_t battOem = 0;
hes_battery_ocv ocvState;
uint32_t fanLevel = 0;
uint32_t fanPpr = 2;
uint32_t fanTestPct = 0;
uint32_t usbHostWanted = 0;
int source = -1;
int32_t temperature = -1000;
hes_battery_format format;
hes_fan_state fan;

struct UsbTxSlot {
	uint8_t buf[HES_SOCCP_MAX_PACKET];
	uint32_t len;
	bool pending;
};

IOLock *usbLock;
uint32_t usbClientRegistered;
uint32_t usbClientOwner;
hes_soccp_state_fn usbClientState;
hes_soccp_rx_fn usbClientRx;
void *usbClientCtx;
bool usbClientDirty;
bool usbLinkUp;
UsbTxSlot usbTx[2];
uint32_t usbVbusValid;
uint32_t usbVbusOnline;
uint32_t usbVbusMv;
uint32_t usbVbusMa;

IOLock *getUsbLock()
{
	IOLock *cur = __atomic_load_n(&usbLock, __ATOMIC_ACQUIRE);
	if (cur)
		return cur;
	IOLock *fresh = IOLockAlloc();
	if (!fresh)
		return nullptr;
	IOLock *expected = nullptr;
	if (__atomic_compare_exchange_n(&usbLock, &expected, fresh, false,
	                                __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE))
		return fresh;
	IOLockFree(fresh);
	return expected;
}

void usbClientStateTrampoline(void *, bool up)
{
	__atomic_store_n(&usbLinkUp, up, __ATOMIC_RELEASE);
	hes_soccp_state_fn fn = nullptr;
	void *ctx = nullptr;
	if (IOLock *lk = getUsbLock()) {
		IOLockLock(lk);
		fn = usbClientState;
		ctx = usbClientCtx;
		IOLockUnlock(lk);
	}
	if (fn)
		fn(ctx, up);
}

void usbClientRxTrampoline(void *, const uint8_t *data, uint32_t len)
{
	hes_soccp_rx_fn fn = nullptr;
	void *ctx = nullptr;
	if (IOLock *lk = getUsbLock()) {
		IOLockLock(lk);
		fn = usbClientRx;
		ctx = usbClientCtx;
		IOLockUnlock(lk);
	}
	if (fn)
		fn(ctx, data, len);
}

void flushUsbTx()
{
	IOLock *lk = getUsbLock();
	if (!lk)
		return;
	for (unsigned i = 0; i < 2U; ++i) {
		uint8_t local[HES_SOCCP_MAX_PACKET];
		uint32_t len = 0U;
		IOLockLock(lk);
		if (usbTx[i].pending) {
			len = usbTx[i].len;
			memcpy(local, usbTx[i].buf, len);
		}
		IOLockUnlock(lk);
		if (len == 0U)
			continue;
		const int rc = hes_soccp_send_raw(local, len);
		if (rc == 0 || rc == -1) {
			IOLockLock(lk);
			usbTx[i].pending = false;
			usbTx[i].len = 0U;
			IOLockUnlock(lk);
		}
		// rc == -2: keep slot pending and retry on next poll tick.
	}
}

struct FanHw {
	bool ready;
	bool pinmuxDone;
	uint8_t pwmType;
	uint8_t pwmSub;
	uint32_t appliedDuty;
	bool appliedPower;
};
FanHw fanHw;
bool fanTrialCensusOK;
IOLock *fanTrialLock;
hes_fan_trial_gate fanTrialGate;
const hes_fan_trial_profile *fanTrialProfile;
uint32_t fanTrialWatchdogReady, fanTrialArmed, fanTrialDone;
IOLock *fanAutomaticLock;
HesFanAutomaticGate fanAutomaticGate;
HesFanAutomatic fanAutomatic;
hes_fan_thermal fanAutomaticThermal{};
bool fanAutomaticCensusOK,fanAutomaticReady;
uint32_t fanAutomaticWatchdogReady,fanAutomaticWatchdogDone;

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

uint32_t sampleFgEdges(uint32_t windowMs, uint64_t *endMsOut, unsigned *samples,
                         uint32_t *elapsedMsOut = nullptr)
{
	if (samples)
		*samples = 0U;
	if (elapsedMsOut)
		*elapsedMsOut = 0U;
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
		                      HES_PMIC_REG_INT_RT_STS, &sts) == 0) {
			if (samples)
				++*samples;
			const bool high = hes_pmic_gpio_input_high(sts);
			if (havePrev && !prevHigh && high)
				++edges;
			prevHigh = high;
			havePrev = true;
		} else {
			// A partial window cannot distinguish a stopped fan from lost reads.
			if (samples)
				*samples = 0U;
			edges = 0U;
			break;
		}
		IODelay(250);
	}
	const uint64_t end = nowMs();
	if (endMsOut)
		*endMsOut = end;
	if (elapsedMsOut)
		*elapsedMsOut = static_cast<uint32_t>(end - start);
	return edges;
}

HesFanTachReadout sampleUpstreamFan(bool requireStill = false)
{
	return hes_fan_tach_gpio_capture([](unsigned reg, uint8_t &status) {
		return baldur_spmi_read8 && baldur_spmi_read8(HES_FAN_FG_GPIO_BUS,
		    HES_FAN_FG_GPIO_PPID, static_cast<uint8_t>(reg), &status) == 0;
	}, []() {
		uint64_t ns = 0;
		absolutetime_to_nanoseconds(mach_absolute_time(), &ns);
		return ns / 1000ULL;
	}, [](unsigned us) { IODelay(us); }, requireStill);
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
	if (rt || rs || rst) {
		printf("HES POWER: fan-census %s invalid identity/status rc=%d/%d/%d\n", label, rt, rs, rst);
		return false;
	}
	for (uint8_t i = 0; i < 8; ++i) {
		const uint8_t reg = static_cast<uint8_t>(0x40U + i);
		const int rc = baldur_spmi_read8(bus, ppid, reg, &regs[i]);
		if (rc != 0) {
			printf("HES POWER: fan-census %s incomplete reg=0x%02x rc=%d\n", label, reg, rc);
			return false;
		}
	}
	printf("HES POWER: fan-census %s b%u:0x%03x apid=%u owner=%u type=%02x sub=%02x st=%02x "
	       "r40=%02x %02x %02x %02x %02x %02x %02x %02x rc=%d/%d/%d\n",
	       label, bus, ppid, apid, owner, type, sub, sts,
	       regs[0], regs[1], regs[2], regs[3], regs[4], regs[5], regs[6], regs[7],
	       rt, rs, rst);
	if (fanLevel == 1U && bus == HES_FAN_PWM_BUS && ppid == HES_FAN_PWM_PPID) {
		hes_fan_pwm_clock clock = {};
		if (hes_fan_pwm_decode_clock(type, sub, regs[1], regs[2], &clock)) {
			printf("HES POWER: fan-clock ro r41=%02x r42=%02x r46=%02x sel=%u "
			       "src_hz=%u bits=%u prediv=%u exp=%u target_ns=%u\n",
			       regs[1], regs[2], regs[6], clock.selector, clock.source_hz,
			       clock.bits, clock.prediv, clock.exponent, HES_FAN_PWM_PERIOD_NS);
		} else {
			printf("HES POWER: fan-clock ro unrecognized layout, raw values only\n");
		}
	}
	if (typeOut)
		*typeOut = type;
	if (subOut)
		*subOut = sub;
	if (ownerOut)
		*ownerOut = owner;
	return true;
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
		unsigned samples = 0U;
		const uint32_t edges = okFg ? sampleFgEdges(200U, nullptr, &samples) : 0U;
		if (samples >= 2U)
			printf("HES POWER: fan-census passive FG edges=%u samples=%u in 200 ms (read-only)\n",
			       edges, samples);
		else
			printf("HES POWER: fan-census passive FG unavailable\n");
		return;
	}
	if (fanLevel == 3U || fanLevel == 4U) {
		const hes_fan_hw_identity ids[HES_FAN_HW_BLOCKS] = {
			{ pwmType, pwmSub, pwmOwner }, { pwmGType, pwmGSub, pwmGOwner },
			{ fgType, fgSub, fgOwner }, { pwrType, pwrSub, pwrOwner }
		};
		fanTrialCensusOK = okPwm && okPwmG && okFg && okPwr && hes_fan_hw_identity_matches(ids);
		if (fanLevel == 4U) {
			fanAutomaticCensusOK = fanTrialCensusOK && fanPpr == 2U && fanTestPct == 0U &&
			    baldur_spmi_write8 && baldur_spmi_write16le;
			printf("HES POWER: fan automatic census=%s; owner/watchdog preparation pending\n",
			       fanAutomaticCensusOK ? "matched" : "unmatched");
			return;
		}
		printf("HES POWER: fan one-shot census=%s; automatic policy stays disconnected\n",
		       fanTrialCensusOK ? "matched" : "unmatched");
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
	if (pwmType == 0x13U) {
		const hes_fan_hw_identity ids[HES_FAN_HW_BLOCKS] = {
			{ pwmType, pwmSub, pwmOwner }, { pwmGType, pwmGSub, pwmGOwner },
			{ fgType, fgSub, fgOwner }, { pwrType, pwrSub, pwrOwner }
		};
		printf("HES POWER: fan type13 candidate identity=%s; active writes remain disabled\n",
		       hes_fan_hw_identity_matches(ids) ? "matched" : "unmatched");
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
			const volatile uint32_t *reg = &regs[(addr - hes_tsens_banks[0].tm_base) / 4U];
			int32_t mc;
			bool ok = hes_tsens_status_to_mc(readMmio32(reg), &mc);
			for (unsigned retry = 0; !ok && retry < 5U; ++retry) {
				IODelay(10);
				ok = hes_tsens_status_to_mc(readMmio32(reg), &mc);
			}
			if (!ok)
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
	fanAutomaticThermal = sample;

	uint32_t edges = 0U;
	hes_fan_tach tachSample = {};
	const hes_fan_tach *tachPtr = nullptr;
	if (fanHw.ready && fanHw.appliedPower && fanPpr > 0U) {
		uint64_t endMs = 0U;
		uint32_t elapsedMs = 0U;
		unsigned samples = 0U;
		edges = sampleFgEdges(250U, &endMs, &samples, &elapsedMs);
		if (samples >= 2U && elapsedMs > 0U) {
			tachSample = { edges, elapsedMs, fanPpr, endMs };
			tachPtr = &tachSample;
		}
	}

	const uint32_t prevDuty = fan.duty_pct;
	uint32_t duty = hes_fan_step(&fan, nowMs(), &sample, tachPtr);
	if (fanHw.ready && fanTestPct >= HES_FAN_PWM_MIN_PCT && fanTestPct <= HES_FAN_PWM_MAX_PCT &&
	    duty < fanTestPct) {
		duty = fanTestPct;
		// The next tach check must use the duty actually requested, including
		// a forced test floor, rather than the preceding thermal curve alone.
		fan.duty_pct = duty;
	}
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

int fanTrialOwner(void *, hes_fan_hw_block block, uint32_t *owner)
{
	uint32_t bus = 0U, ppid = 0U;
	if (!owner || !hes_fan_hw_endpoint(block, &bus, &ppid)) return HES_SPMI_EINVAL;
	IOLockLock(fanTrialLock);
	const int rc = hes_spmi_channel_info(bus, ppid, nullptr, owner);
	IOLockUnlock(fanTrialLock);
	return rc;
}

int fanTrialRead(void *, hes_fan_hw_block block, uint8_t reg, uint8_t *value)
{
	uint32_t bus = 0U, ppid = 0U;
	const bool allowed = reg == 4U || reg == 5U || (reg >= 0x40U && reg <= 0x47U) ||
	    (reg == 0x4AU && (block == HES_FAN_HW_POWER_GPIO || block == HES_FAN_HW_PWM_GPIO));
	if (!allowed || !value || !hes_fan_hw_endpoint(block, &bus, &ppid)) return HES_SPMI_EINVAL;
	IOLockLock(fanTrialLock);
	const int rc = baldur_spmi_read8(bus, ppid, reg, value);
	IOLockUnlock(fanTrialLock);
	return rc;
}

int fanTrialWrite(void *, hes_fan_hw_block block, uint8_t reg, uint8_t value)
{
	uint32_t bus = 0U, ppid = 0U;
	if (!hes_fan_hw_endpoint(block, &bus, &ppid)) return HES_SPMI_EINVAL;
	IOLockLock(fanTrialLock);
	// Check the deadline inside the same gate lock as the actual transfer.
	const int rc = hes_fan_trial_write_allowed(&fanTrialGate, nowMs(), block, reg, value, 1U) ?
	    baldur_spmi_write8(bus, ppid, reg, value) : HES_SPMI_EACCES;
	IOLockUnlock(fanTrialLock);
	return rc;
}

int fanTrialWrite16(void *, hes_fan_hw_block block, uint8_t reg, uint16_t value)
{
	uint32_t bus = 0U, ppid = 0U;
	if (!hes_fan_hw_endpoint(block, &bus, &ppid)) return HES_SPMI_EINVAL;
	IOLockLock(fanTrialLock);
	const int rc = hes_fan_trial_write_allowed(&fanTrialGate, nowMs(), block, reg, value, 2U) ?
	    baldur_spmi_write16le(bus, ppid, reg, value) : HES_SPMI_EACCES;
	IOLockUnlock(fanTrialLock);
	return rc;
}

const hes_fan_hw_io fanTrialIo = { nullptr, fanTrialOwner, fanTrialRead, fanTrialWrite, fanTrialWrite16 };

int fanAutomaticOwner(void *,hes_fan_hw_block block,uint32_t *owner)
{
	uint32_t bus=0,ppid=0;
	if(!owner || !hes_fan_hw_endpoint(block,&bus,&ppid))return HES_SPMI_EINVAL;
	IOLockLock(fanAutomaticLock);
	const int rc=hes_spmi_channel_info(bus,ppid,nullptr,owner);
	IOLockUnlock(fanAutomaticLock);return rc;
}
int fanAutomaticRead(void *,hes_fan_hw_block block,uint8_t reg,uint8_t *value)
{
	uint32_t bus=0,ppid=0;
	const bool allowed=reg==4 || reg==5 || (reg>=0x40 && reg<=0x47) ||
	    (reg==0x4a && (block==HES_FAN_HW_POWER_GPIO || block==HES_FAN_HW_PWM_GPIO));
	if(!allowed || !value || !hes_fan_hw_endpoint(block,&bus,&ppid))return HES_SPMI_EINVAL;
	IOLockLock(fanAutomaticLock);
	const int rc=baldur_spmi_read8(bus,ppid,reg,value);
	IOLockUnlock(fanAutomaticLock);return rc;
}
int fanAutomaticWrite(void *,hes_fan_hw_block block,uint8_t reg,uint8_t value)
{
	uint32_t bus=0,ppid=0;
	if(!hes_fan_hw_endpoint(block,&bus,&ppid))return HES_SPMI_EINVAL;
	IOLockLock(fanAutomaticLock);
	const int rc=fanAutomaticGate.allow(nowMs(),block,reg,value,1)?
	    baldur_spmi_write8(bus,ppid,reg,value):HES_SPMI_EACCES;
	IOLockUnlock(fanAutomaticLock);return rc;
}
int fanAutomaticPair(void *,hes_fan_hw_block block,uint8_t reg,uint16_t value)
{
	uint32_t bus=0,ppid=0;
	if(!hes_fan_hw_endpoint(block,&bus,&ppid))return HES_SPMI_EINVAL;
	IOLockLock(fanAutomaticLock);
	const int rc=fanAutomaticGate.allow(nowMs(),block,reg,value,2)?
	    baldur_spmi_write16le(bus,ppid,reg,value):HES_SPMI_EACCES;
	IOLockUnlock(fanAutomaticLock);return rc;
}
const hes_fan_hw_io fanAutomaticIo={nullptr,fanAutomaticOwner,fanAutomaticRead,
    fanAutomaticWrite,fanAutomaticPair};
bool fanAutomaticUpdate(void *,uint64_t,uint64_t sampled,unsigned pct,bool opening)
{
	IOLockLock(fanAutomaticLock);
	// Use the transfer-time clock, including time spent in baseline capture.
	const bool ok=fanAutomaticGate.update(nowMs(),sampled,pct,opening);
	IOLockUnlock(fanAutomaticLock);return ok;
}
void fanAutomaticDisarm(void *,bool terminal)
{
	IOLockLock(fanAutomaticLock);fanAutomaticGate.disarm(terminal,nowMs());IOLockUnlock(fanAutomaticLock);
}
void fanAutomaticStopped(void *,bool verified)
{
	IOLockLock(fanAutomaticLock);fanAutomaticGate.stopped(verified);IOLockUnlock(fanAutomaticLock);
}
bool fanAutomaticClosed(void *)
{
	IOLockLock(fanAutomaticLock);const bool closed=fanAutomaticGate.closed;
	IOLockUnlock(fanAutomaticLock);return closed;
}
int fanAutomaticMeasure(void *,bool still) { return sampleUpstreamFan(still).rpm; }
const HesFanAutomaticHooks fanAutomaticHooks={nullptr,fanAutomaticUpdate,fanAutomaticDisarm,
    fanAutomaticStopped,fanAutomaticClosed,fanAutomaticMeasure};

void fanAutomaticWatchdog(void *,wait_result_t)
{
	__atomic_store_n(&fanAutomaticWatchdogReady,1U,__ATOMIC_RELEASE);
	while(!__atomic_load_n(&fanAutomaticWatchdogDone,__ATOMIC_ACQUIRE)) {
		IOLockLock(fanAutomaticLock);
		const uint64_t at=nowMs(),refreshed=fanAutomaticGate.refreshed,sampled=fanAutomaticGate.sampled;
		const bool expired=fanAutomaticGate.takeBackup(at);
		IOLockUnlock(fanAutomaticLock);
		if(expired) {
			hes_fan_hw_stop_result stop{};
			const int rc=hes_fan_hw_stop(&fanAutomaticIo,&stop);
			printf("HES POWER: fan automatic watchdog stop rc=%d verified=0x%x now=%llu heartbeat=%llu sample=%llu\n",
			       rc,stop.verified,static_cast<unsigned long long>(at),
			       static_cast<unsigned long long>(refreshed),static_cast<unsigned long long>(sampled));
			break;
		}
		IOSleep(20);
	}
	thread_terminate(current_thread());
}
void initFanAutomatic()
{
	if(!fanAutomaticCensusOK)return;
	fanAutomaticLock=IOLockAlloc();
	if(!fanAutomaticLock)return;
	thread_t guard=THREAD_NULL;
	if(kernel_thread_start(&fanAutomaticWatchdog,nullptr,&guard)!=KERN_SUCCESS)return;
	thread_deallocate(guard);
	const uint64_t began=nowMs();
	while(!__atomic_load_n(&fanAutomaticWatchdogReady,__ATOMIC_ACQUIRE) && nowMs()-began<1000)
		IOSleep(10);
	fanAutomaticReady=__atomic_load_n(&fanAutomaticWatchdogReady,__ATOMIC_ACQUIRE)!=0;
	if(!fanAutomaticReady)__atomic_store_n(&fanAutomaticWatchdogDone,1U,__ATOMIC_RELEASE);
	printf("HES POWER: fan automatic owner ready=%u, nominal PPR=2; no startup output writes\n",
	       fanAutomaticReady?1U:0U);
}
void tickFanAutomatic(HesFanAutomaticPort &port,uint64_t now)
{
	if(!fanAutomaticReady)return;
	const unsigned oldDuty=fanAutomatic.duty,oldFault=fanAutomatic.fault,oldStops=fanAutomatic.stops;
	fanAutomatic.tick(port,now,fanAutomaticThermal,hes_panel_dark_get());
	if(oldDuty!=fanAutomatic.duty || oldFault!=fanAutomatic.fault || oldStops!=fanAutomatic.stops)
		printf("HES POWER: fan automatic on=%u target=%u duty=%u rpm=%d fault=%u cause=%u stop=%u verified=0x%x error=%d\n",
		       fanAutomatic.on?1U:0U,fanAutomatic.target,fanAutomatic.duty,fanAutomatic.rpm,
		       unsigned(fanAutomatic.fault),unsigned(fanAutomatic.cause),unsigned(fanAutomatic.stopped),
		       fanAutomatic.verifiedOff,fanAutomatic.stopError);
}

bool fanTrialDue(uint32_t delay)
{
	IOLockLock(fanTrialLock);
	const bool due = hes_fan_trial_due(&fanTrialGate, nowMs(), delay);
	IOLockUnlock(fanTrialLock);
	return due;
}

bool fanTrialStop(const char *label)
{
	IOLockLock(fanTrialLock);
	hes_fan_trial_close(&fanTrialGate);
	IOLockUnlock(fanTrialLock);
	hes_fan_hw_stop_result stop = {};
	const int rc = hes_fan_hw_stop(&fanTrialIo, &stop);
	printf("HES POWER: fan one-shot %s stop rc=%d verified=0x%x output=%u\n",
	       label, rc, stop.verified, static_cast<unsigned>(stop.output));
	// Readback, even after a timeout, determines confirmation of output-off.
	return stop.verified == HES_FAN_STOP_ALL;
}

void fanTrialWatchdog(void *, wait_result_t)
{
	__atomic_store_n(&fanTrialWatchdogReady, 1U, __ATOMIC_RELEASE);
	while (!__atomic_load_n(&fanTrialArmed, __ATOMIC_ACQUIRE) &&
	       !__atomic_load_n(&fanTrialDone, __ATOMIC_ACQUIRE)) IOSleep(10);
	while (!__atomic_load_n(&fanTrialDone, __ATOMIC_ACQUIRE)) {
		if (fanTrialDue(fanTrialProfile->backup_ms)) {
			(void)fanTrialStop("backup");
			__atomic_store_n(&fanTrialDone, 1U, __ATOMIC_RELEASE);
			break;
		}
		IOSleep(20);
	}
	thread_terminate(current_thread());
}

void runFanTrial()
{
	// Separate opt-in mode: no thermal curve, duty escalation, or auto-retry.
	const hes_fan_trial_profile *profile = hes_fan_trial_profile_for_pct(fanTestPct);
	if (!fanTrialCensusOK || !profile || fanPpr != 2U ||
	    !baldur_spmi_write8 || !baldur_spmi_write16le || fan.thermal_fault ||
	    baldur_cpu_temp_dc() >= 650 || baldur_cpu_temp_dc() < -400) {
		printf("HES POWER: fan one-shot refused: census/arguments/temperature/transport\n");
		return;
	}
	// Read-only preflight precedes arming either writer. A firmware-owned
	// moving rotor must never be stopped merely because we refused entry.
	const auto baseline = sampleUpstreamFan(true);
	printf("HES POWER: fan one-shot RT pre rpm=%d samples=%u periods=%u elapsed_us=%llu observed_us=%llu\n",
	       baseline.rpm, baseline.samples, baseline.periods,
	       static_cast<unsigned long long>(baseline.elapsed_us),
	       static_cast<unsigned long long>(baseline.observed_us));
	if (baseline.rpm != 0) {
		printf("HES POWER: fan one-shot refused: RT baseline not confirmed still\n");
		return;
	}
	fanTrialLock = IOLockAlloc();
	if (!fanTrialLock) return;
	HesUpstreamFanPort upstream(fanTrialIo);
	if (!upstream.entryReady()) {
		printf("HES POWER: fan reference refused: inherited state/owner/identity\n");
		return;
	}
	// Published before worker creation and never changed during the transaction.
	fanTrialProfile = profile;
	thread_t guard = THREAD_NULL;
	if (kernel_thread_start(&fanTrialWatchdog, nullptr, &guard) != KERN_SUCCESS) {
		printf("HES POWER: fan one-shot refused: backup worker unavailable\n");
		return;
	}
	thread_deallocate(guard);
	const uint64_t waitStarted = nowMs();
	while (!__atomic_load_n(&fanTrialWatchdogReady, __ATOMIC_ACQUIRE) && nowMs() - waitStarted < 1000U)
		IOSleep(10);
	IOLockLock(fanTrialLock);
	const bool opened = __atomic_load_n(&fanTrialWatchdogReady, __ATOMIC_ACQUIRE) &&
	    hes_fan_trial_begin_reference(&fanTrialGate, nowMs(), profile->pct);
	IOLockUnlock(fanTrialLock);
	if (!opened) {
		__atomic_store_n(&fanTrialDone, 1U, __ATOMIC_RELEASE);
		printf("HES POWER: fan one-shot refused: backup handshake/gate\n");
		return;
	}
	__atomic_store_n(&fanTrialArmed, 1U, __ATOMIC_RELEASE);
	printf("HES POWER: fan one-shot begin pct=%u window_ms=%u backup_ms=%u\n",
	       profile->pct, profile->run_ms, profile->backup_ms);
	hes::chassis::Check check;
	const int rc = upstream.start(profile->pct, check) ? 0 : HES_SPMI_EIO;
	printf("HES POWER: fan reference apply rc=%d line=%u reg=%u step=%u want=%u got=%u\n",
	       rc, check.line, check.offset, check.step, check.want, check.got);
	// Leave room for the bounded capture and the inter-sample sleep.
	while (rc == 0 && !fanTrialDue(profile->run_ms - 300U)) {
		const auto sample = sampleUpstreamFan();
		printf("HES POWER: fan one-shot RT run rpm=%d samples=%u periods=%u elapsed_us=%llu observed_us=%llu\n",
		       sample.rpm, sample.samples, sample.periods,
		       static_cast<unsigned long long>(sample.elapsed_us),
		       static_cast<unsigned long long>(sample.observed_us));
		if (sample.rpm < 0 || static_cast<unsigned>(sample.rpm) > HES_FAN_RPM_UPPER_BOUND) break;
		sweep(false);
		if (fan.thermal_fault || baldur_cpu_temp_dc() >= 650) break;
		IOSleep(100);
	}
	if (fanTrialStop("primary")) __atomic_store_n(&fanTrialDone, 1U, __ATOMIC_RELEASE);
	// Passive coast-down observations, after closing the write gate. Never
	// delay either output-off transaction to obtain a mechanical sample.
	if (__atomic_load_n(&fanTrialDone, __ATOMIC_ACQUIRE)) {
		for (unsigned i = 0; i < 6; ++i) {
			IOSleep(250);
			const auto after = sampleUpstreamFan();
			printf("HES POWER: fan one-shot RT post rpm=%d samples=%u periods=%u elapsed_us=%llu observed_us=%llu\n",
			       after.rpm, after.samples, after.periods,
			       static_cast<unsigned long long>(after.elapsed_us),
			       static_cast<unsigned long long>(after.observed_us));
		}
	}
	// A failed primary readback leaves the separate profile backup worker armed.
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
	if (usbOK) {
		__atomic_store_n(&usbVbusOnline, usb.online ? 1U : 0U, __ATOMIC_RELAXED);
		__atomic_store_n(&usbVbusMv, usb.voltage_mv, __ATOMIC_RELAXED);
		__atomic_store_n(&usbVbusMa, usb.input_ma, __ATOMIC_RELAXED);
		__atomic_store_n(&usbVbusValid, 1U, __ATOMIC_RELEASE);
	} else {
		__atomic_store_n(&usbVbusValid, 0U, __ATOMIC_RELEASE);
	}
	static bool placeholderLogged = false;
	hes_battery bat;
	if (level == 3 && poll.gauge_valid && hes_power_gauge_valid(&poll.gauge)) {
		hes_power_poll measured = poll;
		// The scalar temperature can still be the unconfigured 27 C value.
		// Use the same independently checked TSENS proxy as the OCV path.
		bool temperatureOK = true;
		if (placeholder && v[HES_BAT_TEMP] == 2700) {
			const int32_t dc = baldur_cpu_temp_dc();
			temperatureOK = !fan.thermal_fault && dc >= -200 && dc <= 850 &&
			    (format.units_per_c == 10U || format.units_per_c == 100U);
			if (temperatureOK) {
				measured.raw[HES_BAT_TEMP] = dc * static_cast<int32_t>(format.units_per_c) / 10;
				measured.valid |= 1U << HES_BAT_TEMP;
			}
		}
		if (temperatureOK && hes_power_read_battery(&measured, &format, &bat)) {
			ocvState = {};
			printf("HES POWER: Honor OEM %u%% raw=%u full_mAh=%u remaining_mAh=%u\n",
			       bat.percent, poll.gauge.capacity_hundredths,
			       poll.gauge.full_mah, poll.gauge.remaining_mah);
			hes_battery_publish(bat, usbOK ? &usb : nullptr);
			return;
		}
	}
	if (level == 3 && placeholder) {
		// sweep() invalidates temperature on any missing or faulted sensor.
		if (battOcv == 1 && !fan.thermal_fault &&
		    hes_battery_ocv_estimate(&ocvState, &poll, baldur_cpu_temp_dc(), &bat)) {
			printf("HES POWER: estimated OCV %u%% filtered_uV=%u temp_dC=%d\n",
			       bat.percent, ocvState.ema_uv, bat.temp_deci_c);
			hes_battery_publish(bat, usbOK ? &usb : nullptr);
			return;
		}
		if (!placeholderLogged) {
			placeholderLogged = true;
			printf("HES POWER: placeholder gauge (cap=5000); suppressing fake 50%% publication\n");
		}
		ocvState = {};
		hes_battery_invalidate(usbOK ? &usb : nullptr);
		return;
	}
	ocvState = {};
	if (level == 3 && hes_power_read_battery(&poll, &format, &bat)) {
		hes_battery_publish(bat, usbOK ? &usb : nullptr);
		return;
	}
	if (level == 3)
		hes_battery_invalidate(usbOK ? &usb : nullptr);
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
	if(fanLevel==4U)initFanAutomatic();
	// The adapter caches peripheral subtypes after entryReady(). Keep that
	// identity for the worker's lifetime, including later PWM adjustments.
	HesFanAutomaticPort automaticPort(fanAutomaticIo,fanAutomaticHooks);
	sweep(true);
	bool soccpMapped = false;
	bool soccpMapFailed = false;
	bool initialized = false;
	const uint64_t sweepMs = fanAutomaticReady ? 1000ULL : fanHw.ready ? 2000ULL : 10000ULL;
	const unsigned reportEvery = fanHw.ready ? 5U : 6U;
	uint64_t next = nowMs() + sweepMs, retry = 0, expiry = 0;
	unsigned scans = 1;
	unsigned reports = 0;
	const uint64_t trialAt = nowMs() + 60000U;
	bool trialAttempted = false;
	for (;;) {
		const uint64_t now = nowMs();
		if (now >= next) {
			// Repeat the observer-only snapshot after ~10 s and ~60 s. No extra FG polling.
			if (fanLevel == 1U && (scans == 1U || scans == 6U))
				(void)dumpFanPeriph("PWM", HES_FAN_PWM_BUS, HES_FAN_PWM_PPID,
				                    nullptr, nullptr, nullptr);
			sweep(scans++ % reportEvery == 0);
			next = now + sweepMs;
		}
		if(fanLevel==4U)tickFanAutomatic(automaticPort,nowMs());
		const bool wantClient = __atomic_load_n(&usbClientRegistered, __ATOMIC_ACQUIRE) != 0U;
		const bool active = (level >= 2U) || wantClient || (usbHostWanted >= 3U);
		if (active && !soccpMapped && !soccpMapFailed) {
			soccpMapped = mapWindow(smem, 0x81D00000ULL, HES_SMEM_BYTES, kIOMapWriteCombineCache) &&
			    mapWindow(ipcc, HES_SOCCP_IPCC_BASE, 0x1000) && mapWindow(mutex3, 0x01F43000ULL, 4);
			if (!soccpMapped) {
				soccpMapFailed = true;
				printf("HES POWER: SOCCP mapping failed\n");
			}
		}
		if (active && soccpMapped && !initialized && now >= retry) {
			initialized = hes_soccp_init(smem.words, HES_SMEM_BYTES, ipcc.words, mutex3.words);
			if (initialized) {
				hes_soccp_set_battmgr_enabled(level >= 2U);
				hes_soccp_set_gauge_enabled(level == 3U && battOem == 1U);
			}
			if (initialized || !retry)
				printf("HES POWER: SOCCP %s %s\n", HES_PMIC_GLINK_CHANNEL,
				       initialized ? "negotiating" : "waiting for SMEM");
			retry = now + 1000;
		}
		if (active && initialized) {
			hes_soccp_set_battmgr_enabled(level >= 2U);
			if (IOLock *lk = getUsbLock()) {
				bool dirty = false;
				uint32_t owner = 0U;
				IOLockLock(lk);
				if (usbClientDirty) {
					dirty = true;
					owner = usbClientOwner;
					usbClientDirty = false;
				}
				IOLockUnlock(lk);
				if (dirty)
					(void)hes_soccp_set_client(owner, &usbClientStateTrampoline,
					                           &usbClientRxTrampoline, nullptr);
			}
			hes_power_poll poll = {};
			const auto rc = hes_soccp_poll(now, &poll);
			if (hes_soccp_is_up())
				flushUsbTx();
			if (reports++ % 1500 == 0 || rc == HES_SOCCP_LOST)
				printf("HES POWER: SOCCP state=%d (0 waiting, 1 ready, 2 sample, 3 lost)\n",
				       static_cast<int>(rc));
			if (rc == HES_SOCCP_SAMPLE) {
				battery(poll);
				// This deadline covers both independent validity domains.
				// battery() already withdrew any rejected gauge; a valid
				// USB observation must still expire if no new sweep arrives.
				expiry = now + 15000;
			} else if (rc == HES_SOCCP_ERROR || rc == HES_SOCCP_LOST || (expiry && now >= expiry)) {
				ocvState = {};
				__atomic_store_n(&source, -1, __ATOMIC_RELEASE);
				__atomic_store_n(&usbVbusValid, 0U, __ATOMIC_RELEASE);
				hes_battery_invalidate(nullptr);
				expiry = 0;
				if (rc == HES_SOCCP_ERROR) {
					printf("HES POWER: corrupt SOCCP link, stopping IPC\n");
					soccpMapFailed = true;
					initialized = false;
					__atomic_store_n(&usbLinkUp, false, __ATOMIC_RELEASE);
				}
			}
		}
		if (fanLevel == 3U && !trialAttempted && now >= trialAt) {
			trialAttempted = true;
			sweep(true);
			runFanTrial();
			continue;
		}
		if (active && soccpMapped) {
			IOSleep(initialized ? 20 : 1000);
		} else {
			// Wake promptly if a USB client registers on the shared link.
			IOSleep(wantClient ? 20 : 250);
		}
	}
}
} // namespace

extern "C" void baldur_platform_ipc_start(void)
{
	if (__atomic_exchange_n(&started, 1U, __ATOMIC_ACQ_REL))
		return;
	hes_sleep_board_start();
	(void)PE_parse_boot_argn("hes-power", &level, sizeof(level));
	(void)PE_parse_boot_argn("hes-fan", &fanLevel, sizeof(fanLevel));
	(void)PE_parse_boot_argn("hes-fan-ppr", &fanPpr, sizeof(fanPpr));
	(void)PE_parse_boot_argn("hes-fan-test-pct", &fanTestPct, sizeof(fanTestPct));
	(void)PE_parse_boot_argn("hes-usb-host", &usbHostWanted, sizeof(usbHostWanted));
	if (fanLevel > 4U)
		fanLevel = 0U;
	if (fanPpr == 0U || fanPpr > 16U)
		fanPpr = 2U;
	if (fanTestPct > 100U)
		fanTestPct = 0U;
	if (level > 3)
		return;
	if (!level && usbHostWanted < 3U)
		return;
	if (level == 3) {
		(void)PE_parse_boot_argn("hes-batt-ocv", &battOcv, sizeof(battOcv));
		(void)PE_parse_boot_argn("hes-batt-oem", &battOem, sizeof(battOem));
		printf("HES POWER: Honor OEM read-only gauge GET=%u\n", battOem == 1U ? 1U : 0U);
		// This opt-in profile uses the units observed on the HES-W00 scalar
		// supply: hundredths of percent/C, mA, negative current into the pack.
		// Explicit boot overrides below still undergo the decoder's checks.
		if (battOem == 1U)
			format = {100U, 100U, 1U, HES_NEGATIVE_CHARGES};
		uint32_t pol = static_cast<uint32_t>(format.polarity);
		(void)PE_parse_boot_argn("hes-batt-cap-div", &format.units_per_percent, sizeof(uint32_t));
		(void)PE_parse_boot_argn("hes-batt-temp-div", &format.units_per_c, sizeof(uint32_t));
		(void)PE_parse_boot_argn("hes-batt-ma-div", &format.units_per_ma, sizeof(uint32_t));
		(void)PE_parse_boot_argn("hes-batt-pol", &pol, sizeof(pol));
		if (pol == HES_POSITIVE_CHARGES || pol == HES_NEGATIVE_CHARGES)
			format.polarity = static_cast<hes_current_polarity>(pol);
		else
			format.polarity = HES_CURRENT_UNVERIFIED;
		printf("HES POWER: placeholder OCV=%d, gauge cap-div=%u temp-div=%u ma-div=%u pol=%u\n",
		       battOcv == 1 ? 1 : 0,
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

extern "C" int hes_soccp_usb_register(uint32_t owner, void (*on_state)(void *, bool),
                                      void (*on_rx)(void *, const uint8_t *, uint32_t), void *ctx)
{
	if (owner == 0U || owner == HES_BATTMGR_OWNER || owner == HES_HONOR_GAUGE_OWNER || !on_rx)
		return -1;
	IOLock *lk = getUsbLock();
	if (!lk)
		return -1;
	IOLockLock(lk);
	usbClientOwner = owner;
	usbClientState = on_state;
	usbClientRx = on_rx;
	usbClientCtx = ctx;
	usbClientDirty = true;
	IOLockUnlock(lk);
	__atomic_store_n(&usbClientRegistered, 1U, __ATOMIC_RELEASE);
	if (__atomic_load_n(&started, __ATOMIC_ACQUIRE) == 0U)
		baldur_platform_ipc_start();
	return 0;
}

extern "C" int hes_soccp_usb_send(const void *data, uint32_t len)
{
	if (!data || len < 12U || len > HES_SOCCP_MAX_PACKET)
		return -1;
	IOLock *lk = getUsbLock();
	if (!lk)
		return -1;
	IOLockLock(lk);
	int rc = -2;
	for (unsigned i = 0; i < 2U; ++i) {
		if (!usbTx[i].pending) {
			memcpy(usbTx[i].buf, data, len);
			usbTx[i].len = len;
			usbTx[i].pending = true;
			rc = 0;
			break;
		}
	}
	IOLockUnlock(lk);
	return rc;
}

extern "C" bool hes_soccp_usb_is_up(void)
{
	return __atomic_load_n(&usbLinkUp, __ATOMIC_ACQUIRE);
}

extern "C" bool hes_power_usb_vbus_sample(bool *online_out, uint32_t *mv_out, uint32_t *ma_out)
{
	if (__atomic_load_n(&usbVbusValid, __ATOMIC_ACQUIRE) == 0U)
		return false;
	if (online_out)
		*online_out = __atomic_load_n(&usbVbusOnline, __ATOMIC_RELAXED) != 0U;
	if (mv_out)
		*mv_out = __atomic_load_n(&usbVbusMv, __ATOMIC_RELAXED);
	if (ma_out)
		*ma_out = __atomic_load_n(&usbVbusMa, __ATOMIC_RELAXED);
	return true;
}
