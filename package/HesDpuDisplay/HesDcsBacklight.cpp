// SPDX-License-Identifier: BSD-2-Clause-Patent
/*
 * Honor WIN Tablet (HES-W00 / HNHES-Q, SM8850P)
 * 14-bit Inverted DBV OLED Backlight Driver (MIPI DCS 0x51 via DSI0 TPG FIFO)
 * with macOS CoreBrightness AppleARMBacklight impersonation.
 *
 * Verified from HES-W00 dtbo_1_match.dtb (ver_002):
 *   - qcom,mdss-dsi-bl-pmic-control-type = "bl_ctrl_dcs"
 *   - qcom,mdss-dsi-bl-inverted-dbv (big-endian 14-bit)
 *   - bl-min-level = 0x0008, bl-max-level = 0x3FFF, brightnessMax = 460 nits
 */
#include <IOKit/IOLib.h>
#include <IOKit/IOPlatformExpert.h>
#include <IOKit/IOService.h>
#include <IOKit/IOTimerEventSource.h>
#include <IOKit/IOWorkLoop.h>
#include <kern/clock.h>
#include <kern/thread_call.h>
#include <libkern/c++/OSBoolean.h>
#include <libkern/c++/OSCollectionIterator.h>
#include <libkern/c++/OSData.h>
#include <libkern/c++/OSDictionary.h>
#include <libkern/c++/OSNumber.h>
#include <libkern/c++/OSSymbol.h>
#include <pexpert/pexpert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "HesDpuProto.h"
#include "../BaldurDpuDisplay/BaldurDpuDisplay.h"

extern "C" bool hes_dsi0_is_cmd_mode_active(uint32_t *ctrl_out, uint32_t *st_out);
extern "C" bool hes_dsi0_send_dcs_bl_14bit(uint16_t level_14bit, uint32_t *ctrl_out, uint32_t *st_out);

namespace {

constexpr uint32_t kMaxLevel        = HES_BL_DBV_MAX;     /* 0x3FFF (14-bit) */
constexpr uint32_t kMinLitLevel     = HES_BL_DBV_MIN;     /* 0x0008 */
constexpr uint32_t kInitLevel       = HES_BL_DBV_DEFAULT; /* 0x1600 (~158 nits) */
constexpr uint32_t kWakeMinLevel    = 0x0180U;
constexpr uint32_t kMinNits         = HES_BL_NITS_MIN;    /* 2 */
constexpr uint32_t kMidNits         = HES_BL_NITS_MID;    /* 140 */
constexpr uint32_t kMaxNits         = HES_BL_NITS_MAX;    /* 460 */
constexpr uint64_t kWakeZeroGuardMs = 650ULL;

volatile int32_t  gStage = 0; /* 0=off, 1=dsi-ok, 3=published, 4=impersonated, <0=fail */
volatile uint32_t gReqCount = 0;
volatile uint32_t gWriteOk = 0;
volatile uint32_t gWriteFail = 0;
volatile uint32_t gApplyRunning = 0;
volatile uint32_t gLastLevel = kInitLevel;
volatile uint32_t gSavedLevel = kInitLevel;
volatile uint64_t gPendingReq = 0; /* bit 63=valid, bit 62=sync_props, bits 13..0=level */
volatile uint32_t gPanelSleeping = 0;
volatile uint64_t gLastWakeMs = 0;
volatile uint64_t gZeroAtMs = 0;

uint64_t blNowMs(void)
{
	uint64_t ns = 0ULL;
	absolutetime_to_nanoseconds(mach_absolute_time(), &ns);
	return ns / 1000000ULL;
}

} // namespace

class HesDcsBacklight : public IOService {
	OSDeclareDefaultStructors(HesDcsBacklight)
	IOWorkLoop *loop = nullptr;
	IOTimerEventSource *wakeGuardTimer = nullptr;
	thread_call_t applyCall = nullptr;
	uint32_t curLevel = kInitLevel;

	static inline const OSMetaClass *gAppleClass = nullptr;
	static inline bool gImpersonating = false;

	bool impersonate()
	{
		const OSSymbol *name = OSSymbol::withCString("AppleARMBacklight");
		gAppleClass = name ? OSMetaClass::getMetaClassWithName(name) : nullptr;
		OSSafeReleaseNULL(name);
		if (!gAppleClass) {
			return false;
		}
		__atomic_store_n(&gImpersonating, true, __ATOMIC_RELEASE);
		return true;
	}

	void publishParameters(uint32_t value, bool writeNitsProp = true)
	{
		if (value > kMaxLevel) value = kMaxLevel;
		if (writeNitsProp) {
			const uint64_t nitsFixed =
			    ((uint64_t)value * ((uint64_t)kMaxNits << 16) + (kMaxLevel / 2U)) / kMaxLevel;
			setProperty("brightness-nits", nitsFixed, 32);
		}
		OSDictionary *brightness = OSDictionary::withCapacity(3);
		OSDictionary *milliNits  = OSDictionary::withCapacity(3);
		OSDictionary *parameters = OSDictionary::withCapacity(2);
		OSNumber *minN     = OSNumber::withNumber(0ULL, 32);
		OSNumber *maxN     = OSNumber::withNumber(kMaxLevel, 32);
		OSNumber *curN     = OSNumber::withNumber(value, 32);
		OSNumber *minMilli = OSNumber::withNumber((uint64_t)kMinNits * 1000ULL, 32);
		OSNumber *maxMilli = OSNumber::withNumber((uint64_t)kMaxNits * 1000ULL, 32);
		OSNumber *curMilli = OSNumber::withNumber(((uint64_t)value * kMaxNits * 1000ULL) / kMaxLevel, 32);
		if (brightness && milliNits && parameters && minN && maxN && curN && minMilli && maxMilli && curMilli) {
			brightness->setObject("min", minN);
			brightness->setObject("max", maxN);
			brightness->setObject("value", curN);
			milliNits->setObject("min", minMilli);
			milliNits->setObject("max", maxMilli);
			milliNits->setObject("value", curMilli);
			parameters->setObject("brightness", brightness);
			parameters->setObject("BrightnessMilliNits", milliNits);
			setProperty("IODisplayParameters", parameters);
		}
		OSSafeReleaseNULL(minN);
		OSSafeReleaseNULL(maxN);
		OSSafeReleaseNULL(curN);
		OSSafeReleaseNULL(minMilli);
		OSSafeReleaseNULL(maxMilli);
		OSSafeReleaseNULL(curMilli);
		OSSafeReleaseNULL(brightness);
		OSSafeReleaseNULL(milliNits);
		OSSafeReleaseNULL(parameters);
	}

	void publishCalibration()
	{
		const int32_t table[5] = {
			(int32_t)(kMinNits << 16),
			(int32_t)(35U << 16),
			(int32_t)(kMidNits << 16),
			(int32_t)(300U << 16),
			(int32_t)(kMaxNits << 16),
		};
		if (OSData *marketing = OSData::withBytes(table, sizeof(table))) {
			setProperty("backlight-marketing-table", marketing);
			marketing->release();
		}
		const int32_t lmaxFixed = (int32_t)(kMaxNits << 16);
		if (OSData *lmax = OSData::withBytes(&lmaxFixed, sizeof(lmaxFixed))) {
			setProperty("LmaxProduct", lmax);
			lmax->release();
		}
		setProperty("LminProduct", (uint64_t)kMinNits << 16, 32);
		setProperty("LmidProduct", (uint64_t)kMidNits << 16, 32);
		OSDictionary *cal = OSDictionary::withCapacity(6);
		if (cal) {
			const struct { const char *key; uint32_t nits; } fields[6] = {
				{ "lMinProduct", kMinNits }, { "lMidProduct", kMidNits }, { "lMaxProduct", kMaxNits },
				{ "lMinPanel",   kMinNits }, { "lMidPanel",   kMidNits }, { "lMaxPanel",   kMaxNits },
			};
			for (unsigned i = 0U; i < 6U; ++i) {
				OSNumber *num = OSNumber::withNumber((uint64_t)fields[i].nits << 16, 32);
				if (num) {
					cal->setObject(fields[i].key, num);
					num->release();
				}
			}
			setProperty("CalibrationTable", cal);
			cal->release();
		}
	}

	void scheduleApply(uint32_t goal, bool syncProps)
	{
		if (goal > kMaxLevel) goal = kMaxLevel;
		uint64_t req = (1ULL << 63) | (syncProps ? (1ULL << 62) : 0ULL) | (uint64_t)(goal & kMaxLevel);
		__atomic_store_n(&gPendingReq, req, __ATOMIC_RELEASE);
		if (applyCall && __atomic_exchange_n(&gApplyRunning, 1U, __ATOMIC_ACQ_REL) == 0U) {
			thread_call_enter(applyCall);
		}
	}

	static void applyWorker(thread_call_param_t param0, thread_call_param_t)
	{
		HesDcsBacklight *self = static_cast<HesDcsBacklight *>(param0);
		for (;;) {
			const uint64_t req = __atomic_exchange_n(&gPendingReq, 0ULL, __ATOMIC_ACQ_REL);
			if ((req >> 63) == 0ULL) break;
			const bool syncProps = ((req >> 62) & 1ULL) != 0ULL;
			const uint16_t goal = static_cast<uint16_t>(req & kMaxLevel);
			if (hes_dsi0_send_dcs_bl_14bit(goal, nullptr, nullptr)) {
				__atomic_store_n(&self->curLevel, (uint32_t)goal, __ATOMIC_RELEASE);
				__atomic_store_n(&gLastLevel, (uint32_t)goal, __ATOMIC_RELEASE);
				__atomic_fetch_add(&gWriteOk, 1U, __ATOMIC_RELAXED);
				if (syncProps) {
					self->publishParameters(goal, true);
				}
			} else {
				__atomic_fetch_add(&gWriteFail, 1U, __ATOMIC_RELAXED);
			}
		}
		__atomic_store_n(&gApplyRunning, 0U, __ATOMIC_RELEASE);
		__atomic_thread_fence(__ATOMIC_SEQ_CST);
		if ((__atomic_load_n(&gPendingReq, __ATOMIC_ACQUIRE) >> 63) != 0ULL && self->applyCall) {
			thread_call_enter(self->applyCall);
		}
	}

	static void wakeGuardFired(OSObject *owner, IOTimerEventSource *)
	{
		HesDcsBacklight *self = static_cast<HesDcsBacklight *>(owner);
		if (!self || __atomic_load_n(&gPanelSleeping, __ATOMIC_ACQUIRE) != 0U) return;
		if (__atomic_load_n(&gLastLevel, __ATOMIC_ACQUIRE) == 0U) {
			uint32_t restore = __atomic_load_n(&gSavedLevel, __ATOMIC_ACQUIRE);
			if (restore < kWakeMinLevel) restore = kInitLevel;
			self->scheduleApply(restore, true);
		}
	}

	static IOReturn updateWakeGuardAction(OSObject *owner, void *arg0, void *, void *, void *)
	{
		HesDcsBacklight *self = static_cast<HesDcsBacklight *>(owner);
		if (!self || !self->wakeGuardTimer) return kIOReturnSuccess;
		if (arg0 != nullptr) self->wakeGuardTimer->setTimeoutMS(350);
		else self->wakeGuardTimer->cancelTimeout();
		return kIOReturnSuccess;
	}

public:
	void handleDisplayPower(bool on)
	{
		if (!on) {
			__atomic_store_n(&gPanelSleeping, 1U, __ATOMIC_RELEASE);
			const uint32_t cur = __atomic_load_n(&gLastLevel, __ATOMIC_ACQUIRE);
			if (cur >= kMinLitLevel) __atomic_store_n(&gSavedLevel, cur, __ATOMIC_RELEASE);
			__atomic_store_n(&gZeroAtMs, blNowMs(), __ATOMIC_RELEASE);
			if (loop && wakeGuardTimer) loop->runAction(&HesDcsBacklight::updateWakeGuardAction, this, nullptr);
			scheduleApply(0U, true);
		} else {
			__atomic_store_n(&gPanelSleeping, 0U, __ATOMIC_RELEASE);
			__atomic_store_n(&gZeroAtMs, 0ULL, __ATOMIC_RELEASE);
			__atomic_store_n(&gLastWakeMs, blNowMs(), __ATOMIC_RELEASE);
			uint32_t restore = __atomic_load_n(&gSavedLevel, __ATOMIC_ACQUIRE);
			if (restore < kWakeMinLevel) restore = kInitLevel;
			scheduleApply(restore, true);
			if (loop && wakeGuardTimer) loop->runAction(&HesDcsBacklight::updateWakeGuardAction, this, (void *)(uintptr_t)1);
		}
	}

	bool startBacklight()
	{
		loop = IOWorkLoop::workLoop();
		wakeGuardTimer = IOTimerEventSource::timerEventSource(this, &HesDcsBacklight::wakeGuardFired);
		applyCall = thread_call_allocate(&HesDcsBacklight::applyWorker, this);
		if (!loop || !wakeGuardTimer || !applyCall ||
		    loop->addEventSource(wakeGuardTimer) != kIOReturnSuccess) {
			return false;
		}
		uint32_t control = 1U;
		PE_parse_boot_argn("backlight-control", &control, sizeof(control));
		bool imp = false;
		if (control == 1U && impersonate()) {
			imp = true;
			setProperty("NativeSandboxGrantProcess", "backboardd,WindowServer,corebrightnessd");
			setProperty("backlight-control", kOSBooleanTrue);
			setProperty("SyncDBV", kOSBooleanFalse);
			setProperty("force-brightness-control", kOSBooleanTrue);
		}
		publishCalibration();
		publishParameters(curLevel, true);
		registerService();
		__atomic_store_n(&gStage, imp ? 4 : 3, __ATOMIC_RELEASE);
		printf("HES BL: registered 14-bit DCS 0x51 backlight (imp=%d init=0x%x max=0x%x)\n",
		       imp ? 1 : 0, curLevel, kMaxLevel);
		return true;
	}

	IOReturn setProperties(OSObject *properties) override
	{
		OSDictionary *dict = OSDynamicCast(OSDictionary, properties);
		if (!dict) return kIOReturnBadArgument;
		bool hasGoal = false;
		bool wroteNits = false;
		uint32_t goal = curLevel;
		if (OSNumber *n = OSDynamicCast(OSNumber, dict->getObject("brightness-nits"))) {
			goal = hes_bl_nits_to_dbv((int32_t)n->unsigned32BitValue(), kMaxNits);
			hasGoal = true;
			wroteNits = true;
		} else if (OSNumber *mn = OSDynamicCast(OSNumber, dict->getObject("BrightnessMilliNits"))) {
			goal = hes_bl_millinits_to_dbv((int32_t)mn->unsigned32BitValue(), kMaxNits);
			hasGoal = true;
		} else if (OSNumber *raw = OSDynamicCast(OSNumber, dict->getObject("brightness"))) {
			goal = raw->unsigned32BitValue();
			if (goal > kMaxLevel) goal = kMaxLevel;
			hasGoal = true;
		} else if (OSNumber *sl = OSDynamicCast(OSNumber, dict->getObject("DisplayServicesBrightness"))) {
			goal = hes_bl_slider_to_dbv((int32_t)sl->unsigned32BitValue(), kMaxNits);
			hasGoal = true;
		}
		if (!hasGoal) return kIOReturnSuccess;
		const uint64_t nowMs = blNowMs();
		const uint64_t wakeMs = __atomic_load_n(&gLastWakeMs, __ATOMIC_ACQUIRE);
		if (goal == 0U && wakeMs != 0ULL && (nowMs - wakeMs) < kWakeZeroGuardMs) {
			return kIOReturnSuccess;
		}
		__atomic_fetch_add(&gReqCount, 1U, __ATOMIC_RELAXED);
		if (goal >= kMinLitLevel) {
			__atomic_store_n(&gSavedLevel, goal, __ATOMIC_RELEASE);
			__atomic_store_n(&gZeroAtMs, 0ULL, __ATOMIC_RELEASE);
			__atomic_store_n(&gPanelSleeping, 0U, __ATOMIC_RELEASE);
		} else if (goal == 0U) {
			const uint32_t cur = __atomic_load_n(&gLastLevel, __ATOMIC_ACQUIRE);
			if (cur >= kMinLitLevel) __atomic_store_n(&gSavedLevel, cur, __ATOMIC_RELEASE);
			__atomic_store_n(&gZeroAtMs, nowMs, __ATOMIC_RELEASE);
			__atomic_store_n(&gPanelSleeping, 1U, __ATOMIC_RELEASE);
		}
		scheduleApply(goal, false);
		publishParameters(goal, !wroteNits);
		return kIOReturnSuccess;
	}
};

HesDcsBacklight::MetaClass HesDcsBacklight::gMetaClass;
const OSMetaClass *const HesDcsBacklight::metaClass = &HesDcsBacklight::gMetaClass;
const OSMetaClass *const HesDcsBacklight::superClass = &IOService::gMetaClass;
HesDcsBacklight::HesDcsBacklight(const OSMetaClass *meta) : IOService(meta) {}
HesDcsBacklight::~HesDcsBacklight() {}
const OSMetaClass *
HesDcsBacklight::getMetaClass() const
{
	return (__atomic_load_n(&gImpersonating, __ATOMIC_ACQUIRE) && gAppleClass) ? gAppleClass : &gMetaClass;
}
OSMetaClassConstructorInit(HesDcsBacklight, IOService, )
OSDefineDefaultStructors(HesDcsBacklight, IOService)

static HesDcsBacklight *gBacklightInst = nullptr;

extern "C" void
baldur_backlight_start(void)
{
	if (__atomic_load_n(&gBacklightInst, __ATOMIC_ACQUIRE) != nullptr) return;
	uint32_t blEn = 1U;
	PE_parse_boot_argn("backlight", &blEn, sizeof(blEn));
	if (blEn == 0U) return;
	uint32_t ctrl = 0U, st = 0U;
	if (!hes_dsi0_is_cmd_mode_active(&ctrl, &st)) {
		__atomic_store_n(&gStage, -1, __ATOMIC_RELEASE);
		printf("HES BL: DSI0 cmd mode inactive (ctrl=0x%x st=0x%x)\n", ctrl, st);
		return;
	}
	__atomic_store_n(&gStage, 1, __ATOMIC_RELEASE);
	HesDcsBacklight *bl = OSTypeAlloc(HesDcsBacklight);
	IOService *platform = IOService::getPlatform();
	if (!bl || !platform || !bl->init() || !bl->attach(platform) || !bl->startBacklight()) {
		if (bl) {
			if (platform) bl->detach(platform);
			bl->release();
		}
		__atomic_store_n(&gStage, -2, __ATOMIC_RELEASE);
		return;
	}
	__atomic_store_n(&gBacklightInst, bl, __ATOMIC_RELEASE);
	bl->release();
}

extern "C" bool
baldur_backlight_power(bool on)
{
	HesDcsBacklight *bl = __atomic_load_n(&gBacklightInst, __ATOMIC_ACQUIRE);
	if (!bl) {
		const uint32_t target = on ? __atomic_load_n(&gSavedLevel, __ATOMIC_ACQUIRE) : 0U;
		return hes_dsi0_send_dcs_bl_14bit((uint16_t)(target ? target : (on ? kInitLevel : 0U)),
		                                  nullptr, nullptr);
	}
	bl->handleDisplayPower(on);
	return true;
}

extern "C" void
baldur_backlight_note_frame(void)
{
	if (__atomic_load_n(&gPanelSleeping, __ATOMIC_ACQUIRE) != 0U) return;
	const uint64_t zeroMs = __atomic_load_n(&gZeroAtMs, __ATOMIC_ACQUIRE);
	if (zeroMs == 0ULL || (blNowMs() - zeroMs) < 650ULL) return;
	HesDcsBacklight *bl = __atomic_load_n(&gBacklightInst, __ATOMIC_ACQUIRE);
	if (bl && __atomic_load_n(&gLastLevel, __ATOMIC_ACQUIRE) == 0U) {
		bl->handleDisplayPower(true);
	}
}

extern "C" bool
baldur_backlight_set_level(uint16_t level_14bit)
{
	if (level_14bit > kMaxLevel) level_14bit = kMaxLevel;
	const bool ok = hes_dsi0_send_dcs_bl_14bit(level_14bit, nullptr, nullptr);
	if (ok) {
		__atomic_store_n(&gLastLevel, (uint32_t)level_14bit, __ATOMIC_RELEASE);
		if (level_14bit >= kMinLitLevel) {
			__atomic_store_n(&gSavedLevel, (uint32_t)level_14bit, __ATOMIC_RELEASE);
		}
		__atomic_fetch_add(&gWriteOk, 1U, __ATOMIC_RELAXED);
	} else {
		__atomic_fetch_add(&gWriteFail, 1U, __ATOMIC_RELAXED);
	}
	return ok;
}

extern "C" size_t
baldur_backlight_format_diag(char *buf, size_t cap)
{
	if (!buf || cap == 0U) return 0U;
	int n = snprintf(buf, cap, "HES-BL st=%d lvl=0x%x req=%u ok=%u fail=%u sleep=%u",
	                 __atomic_load_n(&gStage, __ATOMIC_ACQUIRE),
	                 __atomic_load_n(&gLastLevel, __ATOMIC_ACQUIRE),
	                 __atomic_load_n(&gReqCount, __ATOMIC_ACQUIRE),
	                 __atomic_load_n(&gWriteOk, __ATOMIC_ACQUIRE),
	                 __atomic_load_n(&gWriteFail, __ATOMIC_ACQUIRE),
	                 __atomic_load_n(&gPanelSleeping, __ATOMIC_ACQUIRE));
	return (n > 0) ? ((size_t)n < cap ? (size_t)n : cap - 1U) : 0U;
}
