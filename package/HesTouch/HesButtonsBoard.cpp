// SPDX-License-Identifier: BSD-2-Clause-Patent
/*
 * HES-W00 physical buttons worker (Vol+ TLMM GPIO101, Vol-/Power PMK8850 PON).
 *
 * Boot arguments:
 *   hes-buttons    1 enabled (default), 0 disabled
 *   hes-pwr-sleep  1 System Sleep (default), 0 Consumer Power, 2 display only
 *
 * Uses explicit non-writeback ARM64 inline asm for TLMM MMIO reads so Gunyah
 * Stage-2 always sets ESR_EL2.ISV=1.
 */
#include <IOKit/IODeviceMemory.h>
#include <IOKit/IOLib.h>
#include <kern/sched_prim.h>
#include <kern/thread.h>
#include <mach/mach_time.h>
#include <pexpert/pexpert.h>
#include <stdint.h>

#include "HesButtonsProto.h"
#include "HesSpmiHw.h"
#include "../BaldurDpuDisplay/BaldurDpuDisplay.h"

extern "C" {
bool hes_display_first_flip_seen(void);
bool hes_panel_dark_get(void);
int baldur_spmi_read8(uint32_t bus, uint32_t ppid, uint8_t reg, uint8_t *val_out) __attribute__((weak_import));
int hes_buttons_hid_start(void);
int hes_buttons_hid_publish(uint8_t mask, uint64_t timestamp);
int hes_buttons_hid_publish_sleep(bool pressed, uint64_t timestamp);
void hes_touch_hid_wake(void);
void hes_buttons_start(void);
}

namespace {

constexpr uint64_t kTlmmBase = 0x0F100000ULL;
constexpr uint64_t kTlmmPinStride = 0x1000ULL;
constexpr uint32_t kTlmmIoOff = 0x04U;
constexpr unsigned kFlipPollMs = 50U;
constexpr unsigned kFlipPolls = 200U; // 10 s
constexpr unsigned kPollMs = 20U;

uint32_t gStarted;
IOMemoryMap *gVolUpMap;
volatile uint8_t *gVolUpBase;

bool mapVolUpPin()
{
	if (gVolUpBase)
		return true;
	constexpr uint64_t mask = 0x3FFFULL; // VM16K
	const uint64_t pa = kTlmmBase + static_cast<uint64_t>(HES_BTN_VOLUP_GPIO) * kTlmmPinStride;
	const uint64_t skew = pa & mask;
	const uint64_t size = (skew + 0x10ULL + mask) & ~mask;
	IODeviceMemory *mem = IODeviceMemory::withRange(pa & ~mask, size);
	gVolUpMap = mem ? mem->map(kIOMapAnywhere | kIOMapInhibitCache | kIOMapReadOnly) : nullptr;
	OSSafeReleaseNULL(mem);
	if (!gVolUpMap || gVolUpMap->getLength() < size) {
		OSSafeReleaseNULL(gVolUpMap);
		return false;
	}
	gVolUpBase = reinterpret_cast<volatile uint8_t *>(gVolUpMap->getVirtualAddress() + skew);
	return true;
}

uint32_t readVolUpIo()
{
	const volatile uint32_t *addr =
	    reinterpret_cast<const volatile uint32_t *>(gVolUpBase + kTlmmIoOff);
	uint32_t v = 1U;
#if defined(__aarch64__)
	// Explicit non-writeback load so Gunyah Stage-2 sets ESR_EL2.ISV=1.
	__asm__ volatile("ldr %w0, [%1]" : "=r"(v) : "r"(addr) : "memory");
	__asm__ volatile("dsb ld" ::: "memory");
#else
	v = *addr;
#endif
	return v;
}

void worker(void *, wait_result_t)
{
	unsigned polls = 0U;
	while (!hes_display_first_flip_seen() && polls++ < kFlipPolls)
		IOSleep(kFlipPollMs);

	if (!mapVolUpPin()) {
		printf("HES BUTTONS: TLMM GPIO%u map failed\n", HES_BTN_VOLUP_GPIO);
		return;
	}

	const int hrc = hes_buttons_hid_start();
	if (hrc != 0) {
		printf("HES BUTTONS: HID start failed rc=%d\n", hrc);
		return;
	}

	uint32_t pwrSleep = 1U;
	(void)PE_parse_boot_argn("hes-pwr-sleep", &pwrSleep, sizeof(pwrSleep));
	const bool displayOnly = (pwrSleep == 2U);
	const bool haveSpmi = (baldur_spmi_read8 != nullptr);
	printf("HES BUTTONS: monitoring GPIO%u(Vol+) %s pwr_sleep=%u\n", HES_BTN_VOLUP_GPIO,
	       haveSpmi ? "+ PMK8850 PON(Power/Vol-)" : "(SPMI unavailable)", pwrSleep);

	struct hes_buttons_state state = {};
	uint8_t lastConsumerMask = 0U;
	bool lastPowerDown = false;
	bool buttonBlank = false;
	bool spmiWarned = false;
	for (;;) {
		const uint32_t volUpIo = readVolUpIo();
		uint8_t ponRt = 0U;
		bool ponValid = false;
		if (haveSpmi) {
			const int src = baldur_spmi_read8(HES_SPMI_PON_BUS, HES_SPMI_PON_PPID,
			                                  HES_PMIC_REG_INT_RT_STS, &ponRt);
			ponValid = (src == 0);
			if (!ponValid && !spmiWarned) {
				spmiWarned = true;
				printf("HES BUTTONS: PON SPMI read failed rc=%d\n", src);
			}
		}

		uint8_t raw = hes_buttons_decode_raw(volUpIo, ponRt, ponValid);
		// A lost PON sample must not turn a held key into a second toggle.
		if (displayOnly && !ponValid)
			raw |= state.stable_mask & HES_BTN_POWER;
		uint8_t reportMask = 0U;
		bool changed = false;
		bool wake = false;
		const bool dark = hes_panel_dark_get();
		if (!dark)
			buttonBlank = false;
		hes_buttons_step(&state, raw, dark, &reportMask, &changed, &wake);

		if (wake) {
			// Keep ownership until the asynchronous restore actually lights the panel.
			if (buttonBlank) {
				const bool queued = baldur_backlight_power(true);
				printf("HES BUTTONS: display restore requested rc=%d\n", queued ? 0 : -1);
			} else {
				printf("HES BUTTONS: dark-panel Power wake\n");
			}
			hes_touch_hid_wake();
		}
		if (changed) {
			const uint64_t ts = mach_absolute_time();
			const bool pwrDown = (reportMask & HES_BTN_POWER) != 0U;
			if (pwrSleep != 0U)
				reportMask &= ~HES_BTN_POWER;
			if (reportMask != lastConsumerMask) {
				const int prc = hes_buttons_hid_publish(reportMask, ts);
				lastConsumerMask = reportMask;
				printf("HES BUTTONS: mask=0x%02x (pwr=%d vol+=%d vol-=%d) rc=%d\n",
				       reportMask,
				       (reportMask & HES_BTN_POWER) ? 1 : 0,
				       (reportMask & HES_BTN_VOL_UP) ? 1 : 0,
				       (reportMask & HES_BTN_VOL_DOWN) ? 1 : 0,
				       prc);
			}
			if (pwrSleep != 0U && pwrDown != lastPowerDown) {
				lastPowerDown = pwrDown;
				if (!displayOnly) {
					const int prc = hes_buttons_hid_publish_sleep(pwrDown, ts);
					printf("HES BUTTONS: sleep=%d rc=%d\n", pwrDown ? 1 : 0, prc);
				} else if (pwrDown) {
					buttonBlank = true;
					const bool queued = baldur_backlight_power(false);
					printf("HES BUTTONS: display blank requested rc=%d\n", queued ? 0 : -1);
				}
			}
		}
		IOSleep(kPollMs);
	}
}

} // namespace

extern "C" void hes_buttons_start(void)
{
	if (__atomic_exchange_n(&gStarted, 1U, __ATOMIC_ACQ_REL))
		return;
	uint32_t enabled = 1U;
	(void)PE_parse_boot_argn("hes-buttons", &enabled, sizeof(enabled));
	if (enabled == 0U) {
		printf("HES BUTTONS: disabled via hes-buttons=0\n");
		return;
	}
	thread_t thread = THREAD_NULL;
	if (kernel_thread_start(&worker, nullptr, &thread) == KERN_SUCCESS)
		thread_deallocate(thread);
	else
		printf("HES BUTTONS: worker start failed\n");
}
