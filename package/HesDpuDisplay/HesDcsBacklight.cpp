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
#include <IOKit/IOLocks.h>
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
#include <string.h>

#include "HesDpuProto.h"
#include "../BaldurDpuDisplay/BaldurDpuDisplay.h"
#include "HesTouch/HesTouchProto.h"

extern "C" bool hes_dsi0_is_cmd_mode_active(uint32_t *ctrl_out, uint32_t *st_out);
extern "C" bool hes_dsi0_send_dcs_bl_14bit_ex(uint16_t level_14bit, uint32_t *ctrl_out, uint32_t *st_out,
                                              bool *triggered_out);
extern "C" bool hes_panel_dark_get(void);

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
volatile uint32_t gLastLevel = kInitLevel;
volatile uint32_t gSavedLevel = kInitLevel;
volatile uint32_t gPanelSleeping = 0;
volatile uint64_t gLastWakeMs = 0;
volatile uint64_t gZeroAtMs = 0;
volatile uint64_t gLastDirectNitsMs = 0;
volatile uint32_t gDiagLogs = 0;

/* gPanel holds the newest brightness request and what the panel was last told.
 * gPanelLock guards it. gSendLock keeps requests in order from take to
 * complete, whichever thread sends them; it is always taken first. */
IOLock *gPanelLock = nullptr;
IOLock *gSendLock = nullptr;
struct hes_panel_gate gPanel;
bool gPanelDark = false; /* atomic copy of gPanel.dark for hes_panel_dark_get() */

/* baldur_backlight_power() can come before baldur_backlight_start(). */
IOLock *lazyLock(IOLock **slot)
{
	IOLock *lock = __atomic_load_n(slot, __ATOMIC_ACQUIRE);
	if (lock) return lock;
	IOLock *fresh = IOLockAlloc();
	if (!fresh) return nullptr;
	if (__atomic_compare_exchange_n(slot, &lock, fresh, false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
		return fresh;
	}
	IOLockFree(fresh);
	return lock;
}

/* Queue a level. A blank turns the gate dark here, before anything is sent.
 * Returns the generation of the request, 0 when there is no lock. */
uint32_t panelRequest(uint32_t level, bool syncProps)
{
	IOLock *lock = lazyLock(&gPanelLock);
	if (!lock) return 0U;
	if (level > kMaxLevel) level = kMaxLevel;
	IOLockLock(lock);
	const uint32_t gen = hes_panel_gate_request(&gPanel, (uint16_t)level, syncProps);
	__atomic_store_n(&gPanelDark, gPanel.dark, __ATOMIC_RELEASE);
	IOLockUnlock(lock);
	return gen;
}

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
		/* The call is coalesced while queued and queued again while running. */
		if (panelRequest(goal, syncProps) != 0U && applyCall) {
			thread_call_enter(applyCall);
		}
	}

	static void applyWorker(thread_call_param_t param0, thread_call_param_t)
	{
		HesDcsBacklight *self = static_cast<HesDcsBacklight *>(param0);
		if (applyPending(self)) self->armRetry();
	}

	void armRetry()
	{
		if (loop && wakeGuardTimer) {
			loop->runAction(&HesDcsBacklight::updateWakeGuardAction, this, (void *)(uintptr_t)1);
		}
	}

	/* Runs HES_PANEL_RESTORE_MS after a wake or a failed restore. */
	static void wakeGuardFired(OSObject *owner, IOTimerEventSource *)
	{
		HesDcsBacklight *self = static_cast<HesDcsBacklight *>(owner);
		if (!self || __atomic_load_n(&gPanelSleeping, __ATOMIC_ACQUIRE) != 0U) return;
		IOLock *lock = lazyLock(&gPanelLock);
		if (!lock) return;
		IOLockLock(lock);
		const bool retry = hes_panel_gate_retry(&gPanel);
		const bool blanked = gPanel.level == 0U && !gPanel.pending;
		IOLockUnlock(lock);
		if (retry) {
			if (self->applyCall) thread_call_enter(self->applyCall);
		} else if (blanked && __atomic_load_n(&gLastLevel, __ATOMIC_ACQUIRE) == 0U) {
			/* A blank overtook the wake: the display is on, the panel is not. */
			uint32_t restore = __atomic_load_n(&gSavedLevel, __ATOMIC_ACQUIRE);
			if (restore < kWakeMinLevel) restore = kInitLevel;
			self->scheduleApply(restore, true);
		}
	}

	static IOReturn updateWakeGuardAction(OSObject *owner, void *arg0, void *, void *, void *)
	{
		HesDcsBacklight *self = static_cast<HesDcsBacklight *>(owner);
		if (!self || !self->wakeGuardTimer) return kIOReturnSuccess;
		if (arg0 != nullptr) self->wakeGuardTimer->setTimeoutMS(HES_PANEL_RESTORE_MS);
		else self->wakeGuardTimer->cancelTimeout();
		return kIOReturnSuccess;
	}

public:
	/* Send whatever is queued, newest level only. self is null when no backlight
	 * service is published. Returns true when a failed restore needs a retry. */
	static bool applyPending(HesDcsBacklight *self)
	{
		IOLock *lock = lazyLock(&gPanelLock);
		IOLock *send = lazyLock(&gSendLock);
		if (!lock || !send) return false;
		bool retry = false;
		IOLockLock(send);
		for (;;) {
			struct hes_panel_request req = {};
			IOLockLock(lock);
			const bool taken = hes_panel_gate_take(&gPanel, &req);
			IOLockUnlock(lock);
			if (!taken) break;

			bool triggered = false;
			uint32_t ctrl = 0U, st = 0U;
			const bool ok = hes_dsi0_send_dcs_bl_14bit_ex(req.level, &ctrl, &st, &triggered);
			if (ok) {
				__atomic_store_n(&gLastLevel, (uint32_t)req.level, __ATOMIC_RELEASE);
				__atomic_fetch_add(&gWriteOk, 1U, __ATOMIC_RELAXED);
			} else {
				__atomic_fetch_add(&gWriteFail, 1U, __ATOMIC_RELAXED);
			}
			IOLockLock(lock);
			const bool prevDark = gPanel.dark;
			retry = hes_panel_gate_complete(&gPanel, &req, ok, triggered);
			const bool newDark = gPanel.dark;
			__atomic_store_n(&gPanelDark, newDark, __ATOMIC_RELEASE);
			IOLockUnlock(lock);

			if (!ok || newDark != prevDark ||
			    __atomic_load_n(&gDiagLogs, __ATOMIC_RELAXED) < 12U) {
				if (ok && newDark == prevDark) {
					__atomic_fetch_add(&gDiagLogs, 1U, __ATOMIC_RELAXED);
				}
				printf("HES BL: apply lvl=0x%x ok=%d trig=%d dark=%d->%d ctrl=0x%x st=0x%x\n",
				       req.level, ok ? 1 : 0, triggered ? 1 : 0,
				       prevDark ? 1 : 0, newDark ? 1 : 0, ctrl, st);
			}

			if (ok && self) {
				__atomic_store_n(&self->curLevel, (uint32_t)req.level, __ATOMIC_RELEASE);
				if (req.sync) self->publishParameters(req.level, true);
			}
		}
		IOLockUnlock(send);
		return retry;
	}

	/* Queue a level and wait until it is out. When a newer request replaced it
	 * meanwhile, the result is that of the newer one. */
	static bool applyNow(HesDcsBacklight *self, uint32_t level)
	{
		const uint32_t gen = panelRequest(level, false);
		if (gen == 0U) return false;
		if (applyPending(self) && self) self->armRetry();
		IOLock *lock = lazyLock(&gPanelLock);
		IOLockLock(lock);
		const bool ok = !hes_panel_gate_newer(gen, gPanel.done_gen) && gPanel.done_ok;
		IOLockUnlock(lock);
		return ok;
	}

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
			const uint8_t force = 1U;
			if (OSData *data = OSData::withBytes(&force, sizeof(force))) {
				setProperty("force-brightness-control", data);
				data->release();
			}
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
		if (OSCollectionIterator *it = OSCollectionIterator::withCollection(dict)) {
			while (const OSSymbol *sym = OSDynamicCast(OSSymbol, it->getNextObject())) {
				if (OSObject *val = dict->getObject(sym)) {
					setProperty(sym, val);
				}
			}
			it->release();
		}
		bool hasGoal = false;
		bool wroteNits = false;
		const char *srcKey = nullptr;
		uint32_t goal = curLevel;
		const uint64_t nowMs = blNowMs();
		if (OSNumber *mn = OSDynamicCast(OSNumber, dict->getObject("BrightnessMilliNits"))) {
			const int32_t raw = (int32_t)mn->unsigned32BitValue();
			goal = hes_bl_millinits_to_dbv(raw, kMaxNits);
			if (raw > 0 && goal < kMinLitLevel) goal = kMinLitLevel;
			if (raw > 0) __atomic_store_n(&gLastDirectNitsMs, nowMs, __ATOMIC_RELEASE);
			hasGoal = true;
			srcKey = "milliNits";
		} else if (OSNumber *n = OSDynamicCast(OSNumber, dict->getObject("brightness-nits"))) {
			const int32_t raw = (int32_t)n->unsigned32BitValue();
			goal = hes_bl_nits_to_dbv(raw, kMaxNits);
			if (raw > 0 && goal < kMinLitLevel) goal = kMinLitLevel;
			if (raw > 0) __atomic_store_n(&gLastDirectNitsMs, nowMs, __ATOMIC_RELEASE);
			hasGoal = true;
			wroteNits = true;
			srcKey = "nits";
		} else if (OSNumber *b = OSDynamicCast(OSNumber, dict->getObject("brightness"))) {
			const int32_t raw = (int32_t)b->unsigned32BitValue();
			goal = (raw <= 0) ? 0U : ((uint32_t)raw > kMaxLevel ? kMaxLevel : (uint32_t)raw);
			if (raw > 0) __atomic_store_n(&gLastDirectNitsMs, nowMs, __ATOMIC_RELEASE);
			hasGoal = true;
			srcKey = "raw";
		} else if (OSNumber *sl = OSDynamicCast(OSNumber, dict->getObject("DisplayServicesBrightness"))) {
			const int32_t raw = (int32_t)sl->unsigned32BitValue();
			goal = hes_bl_slider_to_dbv(raw, kMaxNits);
			if (raw > 0 && goal < kMinLitLevel) goal = kMinLitLevel;
			if (raw > 0) __atomic_store_n(&gLastDirectNitsMs, nowMs, __ATOMIC_RELEASE);
			hasGoal = true;
			srcKey = "dsb";
		} else {
			const uint64_t lastDirect = __atomic_load_n(&gLastDirectNitsMs, __ATOMIC_ACQUIRE);
			const bool allowFallback = (lastDirect == 0ULL) ||
			    (nowMs >= lastDirect && (nowMs - lastDirect) >= 250ULL);
			if (allowFallback) {
				if (OSDictionary *dbDict = OSDynamicCast(OSDictionary, dict->getObject("DisplayBrightness"))) {
					static const char *const kNitsKeys[3] = { "Nits", "NitsPhysical", "NitsSDR" };
					bool sawNitsKey = false;
					int32_t nv = 0;
					for (unsigned ki = 0U; ki < 3U && nv <= 0; ++ki) {
						if (OSNumber *cand = OSDynamicCast(OSNumber, dbDict->getObject(kNitsKeys[ki]))) {
							sawNitsKey = true;
							const int32_t v = (int32_t)cand->unsigned32BitValue();
							if (v > 0) nv = v;
						}
					}
					if (nv > 0) {
						const int32_t nvFixed = (nv <= (int32_t)kMaxNits) ? (nv << 16) : nv;
						goal = hes_bl_nits_to_dbv(nvFixed, kMaxNits);
						if (goal < kMinLitLevel) goal = kMinLitLevel;
						hasGoal = true;
						srcKey = "DB.Nits";
					} else if (OSNumber *db = OSDynamicCast(OSNumber, dbDict->getObject("Brightness"))) {
						const int32_t bv = (int32_t)db->unsigned32BitValue();
						if (bv >= 0 && bv <= 0x10000) {
							goal = (bv == 0) ? 0U : hes_bl_slider_to_dbv(bv, kMaxNits);
							if (bv > 0 && goal < kMinLitLevel) goal = kMinLitLevel;
							hasGoal = true;
							srcKey = "DB.Brt";
						}
					} else if (sawNitsKey) {
						goal = 0U;
						hasGoal = true;
						srcKey = "DB.Nits0";
					}
				} else if (OSNumber *sp = OSDynamicCast(OSNumber, dict->getObject("DisplayBrightnessSliderPosition"))) {
					const int32_t sv = (int32_t)sp->unsigned32BitValue();
					if (sv >= 0 && sv <= 0x10000) {
						goal = (sv == 0) ? 0U : hes_bl_slider_to_dbv(sv, kMaxNits);
						if (sv > 0 && goal < kMinLitLevel) goal = kMinLitLevel;
						hasGoal = true;
						srcKey = "slider";
					}
				}
			}
		}
		if (!hasGoal) return kIOReturnSuccess;
		const uint64_t wakeMs = __atomic_load_n(&gLastWakeMs, __ATOMIC_ACQUIRE);
		if (goal == 0U && wakeMs != 0ULL && nowMs >= wakeMs && (nowMs - wakeMs) < kWakeZeroGuardMs) {
			return kIOReturnSuccess;
		}
		const uint32_t reqNum = __atomic_add_fetch(&gReqCount, 1U, __ATOMIC_RELAXED);
		if (reqNum <= 12U || goal == 0U) {
			printf("HES BL: req#%u src=%s goal=0x%x\n", reqNum, srcKey ? srcKey : "?", goal);
		}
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
		return HesDcsBacklight::applyNow(nullptr, target ? target : (on ? kInitLevel : 0U));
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
	const bool ok = HesDcsBacklight::applyNow(__atomic_load_n(&gBacklightInst, __ATOMIC_ACQUIRE), level_14bit);
	if (ok && level_14bit >= kMinLitLevel) {
		__atomic_store_n(&gSavedLevel, (uint32_t)level_14bit, __ATOMIC_RELEASE);
	}
	return ok;
}

/* True from the moment a blank is requested until a later nonzero level is
 * confirmed, or the blank turns out never to have been sent. */
extern "C" bool
hes_panel_dark_get(void)
{
	return __atomic_load_n(&gPanelDark, __ATOMIC_ACQUIRE);
}

extern "C" size_t
baldur_backlight_format_diag(char *buf, size_t cap)
{
	if (!buf || cap == 0U) return 0U;
	int n = snprintf(buf, cap, "HES-BL st=%d lvl=0x%x req=%u ok=%u fail=%u sleep=%u dark=%d",
	                 __atomic_load_n(&gStage, __ATOMIC_ACQUIRE),
	                 __atomic_load_n(&gLastLevel, __ATOMIC_ACQUIRE),
	                 __atomic_load_n(&gReqCount, __ATOMIC_ACQUIRE),
	                 __atomic_load_n(&gWriteOk, __ATOMIC_ACQUIRE),
	                 __atomic_load_n(&gWriteFail, __ATOMIC_ACQUIRE),
	                 __atomic_load_n(&gPanelSleeping, __ATOMIC_ACQUIRE),
	                 hes_panel_dark_get() ? 1 : 0);
	return (n > 0) ? ((size_t)n < cap ? (size_t)n : cap - 1U) : 0U;
}
