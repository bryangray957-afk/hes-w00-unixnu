// SPDX-License-Identifier: BSD-2-Clause-Patent
/*
 * HES-W00 (SM8850P) kernel SPMI PMIC Arbiter v7/v8 bus driver.
 *
 * Exports baldur_spmi_read8 / baldur_spmi_write8 / baldur_spmi_write16le (consumed by ArmCpu,
 * HesCameraBoard, HesButtonsBoard, HesPowerBoard) and hes_spmi_channel_info.
 *
 * Boot argument:
 *   hes-spmi  1 enabled (default), 0 disabled (zero MMIO access)
 *
 * Every MMIO access uses explicit non-writeback ARM64 inline asm so Gunyah
 * Stage-2 always sets ESR_EL2.ISV=1. Writes require EE0 ownership and a
 * matching PERPH_TYPE/SUBTYPE readback across both obsrvr and chnls.
 */
#include <IOKit/IODeviceMemory.h>
#include <IOKit/IOLib.h>
#include <IOKit/IOLocks.h>
#include <kern/sched_prim.h>
#include <kern/thread.h>
#include <pexpert/pexpert.h>
#include <stdint.h>
#include <sys/errno.h>

#include "HesSpmiHw.h"
#include "HesSpmiProto.h"

extern "C" {
bool hes_display_first_flip_seen(void);
void hes_spmi_start(void);
int baldur_spmi_read8(uint32_t bus, uint32_t ppid, uint8_t reg, uint8_t *val_out);
int baldur_spmi_write8(uint32_t bus, uint32_t ppid, uint8_t reg, uint8_t val);
int baldur_spmi_write16le(uint32_t bus, uint32_t ppid, uint8_t reg, uint16_t val);
int hes_spmi_channel_info(uint32_t bus, uint32_t ppid, uint32_t *apid_out, uint32_t *owner_out);
}

namespace {

constexpr unsigned kCacheCap = 32U;
constexpr unsigned kFlipPollMs = 50U;
constexpr unsigned kFlipPolls = 200U; // 10 s

struct Window {
	IOMemoryMap *map;
	volatile uint8_t *base;
};

struct CacheEntry {
	bool     valid;
	bool     rw_verified;
	uint8_t  bus;
	uint16_t ppid;
	uint32_t apid;
	uint32_t owner;
};

uint32_t gStarted;
uint32_t gEnabled = 1U;
IOLock *gLock;

Window gWin[6]; // indexed by enum hes_spmi_region
bool gProbed;
bool gProbeFailed;
hes_spmi_info gInfo;
CacheEntry gCache[kCacheCap];

IOLock *getLock()
{
	IOLock *cur = __atomic_load_n(&gLock, __ATOMIC_ACQUIRE);
	if (cur)
		return cur;
	IOLock *fresh = IOLockAlloc();
	if (!fresh)
		return nullptr;
	IOLock *expected = nullptr;
	if (__atomic_compare_exchange_n(&gLock, &expected, fresh, false,
	                                __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE))
		return fresh;
	IOLockFree(fresh);
	return expected;
}

bool mapWindow(Window &w, uint64_t pa, uint64_t len)
{
	if (w.base)
		return true;
	constexpr uint64_t mask = 0x3FFFULL; // VM16K
	const uint64_t skew = pa & mask;
	const uint64_t size = (skew + len + mask) & ~mask;
	IODeviceMemory *mem = IODeviceMemory::withRange(pa & ~mask, size);
	w.map = mem ? mem->map(kIOMapAnywhere | kIOMapInhibitCache) : nullptr;
	OSSafeReleaseNULL(mem);
	if (!w.map || w.map->getLength() < size) {
		OSSafeReleaseNULL(w.map);
		return false;
	}
	w.base = reinterpret_cast<volatile uint8_t *>(w.map->getVirtualAddress() + skew);
	return true;
}

uint32_t mmioRead32(void *, enum hes_spmi_region rgn, uint32_t off)
{
	const unsigned idx = static_cast<unsigned>(rgn);
	if (idx >= 6U || !gWin[idx].base)
		return 0xFFFFFFFFU;
	const volatile uint32_t *addr =
	    reinterpret_cast<const volatile uint32_t *>(gWin[idx].base + off);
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

void mmioWrite32(void *, enum hes_spmi_region rgn, uint32_t off, uint32_t val)
{
	const unsigned idx = static_cast<unsigned>(rgn);
	if (idx >= 6U || !gWin[idx].base)
		return;
	volatile uint32_t *addr =
	    reinterpret_cast<volatile uint32_t *>(gWin[idx].base + off);
#if defined(__aarch64__)
	__asm__ volatile("dsb sy" ::: "memory");
	__asm__ volatile("str %w0, [%1]" :: "r"(val), "r"(addr) : "memory");
	__asm__ volatile("dsb sy" ::: "memory");
#else
	*addr = val;
#endif
}

const hes_spmi_mmio kIo = { nullptr, &mmioRead32, &mmioWrite32 };

// Caller holds gLock.
int ensureInitLocked()
{
	if (__atomic_load_n(&gEnabled, __ATOMIC_ACQUIRE) == 0U)
		return -ENODEV;
	if (gProbed)
		return 0;
	if (gProbeFailed)
		return -EIO;

	if (!mapWindow(gWin[HES_SPMI_RGN_CORE], HES_SPMI_CORE_BASE, HES_SPMI_CORE_SIZE) ||
	    !mapWindow(gWin[HES_SPMI_RGN_MAP], HES_SPMI_CHNL_MAP_BASE, HES_SPMI_CHNL_MAP_SIZE) ||
	    !mapWindow(gWin[HES_SPMI_RGN_OWNER0], HES_SPMI_OWNER0_BASE, HES_SPMI_OWNER_SIZE) ||
	    !mapWindow(gWin[HES_SPMI_RGN_OBSRVR], HES_SPMI_OBSRVR_BASE, HES_SPMI_OBSRVR_SIZE)) {
		printf("HES SPMI: core/map/owner0/obsrvr mapping failed\n");
		gProbeFailed = true;
		return -ENOMEM;
	}

	const int rc = hes_spmi_probe(&kIo, &gInfo);
	if (rc != HES_SPMI_OK) {
		printf("HES SPMI: probe failed rc=%d\n", rc);
		gProbeFailed = true;
		return rc;
	}

	if (gInfo.is_v8 && gInfo.bus1_count > 0U) {
		if (!mapWindow(gWin[HES_SPMI_RGN_OWNER1], HES_SPMI_OWNER1_BASE, HES_SPMI_OWNER_SIZE)) {
			printf("HES SPMI: owner1 mapping failed; bus1 unavailable\n");
			gInfo.bus1_count = 0U;
		}
	}

	gProbed = true;
	return 0;
}

// Caller holds gLock.
int ensureChnlsLocked()
{
	if (!mapWindow(gWin[HES_SPMI_RGN_CHNLS], HES_SPMI_CHNLS_BASE, HES_SPMI_CHNLS_SIZE)) {
		printf("HES SPMI: chnls mapping failed\n");
		return -ENOMEM;
	}
	return 0;
}

// Caller holds gLock.
CacheEntry *lookupOrResolveLocked(uint32_t bus, uint32_t ppid, bool requireEe0, int *errOut)
{
	if (bus > 1U || ppid > gInfo.ppid_mask) {
		*errOut = -EINVAL;
		return nullptr;
	}
	for (CacheEntry &e : gCache) {
		if (e.valid && e.bus == bus && e.ppid == ppid) {
			hes_spmi_channel current = {};
			const int rc = hes_spmi_check_channel(&kIo, &gInfo, bus, ppid, e.apid, requireEe0, &current);
			if (rc != HES_SPMI_OK) {
				e.valid = false;
				e.rw_verified = false;
				*errOut = rc;
				return nullptr;
			}
			if (e.owner != current.owner) e.rw_verified = false;
			e.owner = current.owner;
			*errOut = 0;
			return &e;
		}
	}

	hes_spmi_channel ch = {};
	const int rc = hes_spmi_find_channel(&kIo, &gInfo, bus, ppid, requireEe0, &ch);
	if (rc != HES_SPMI_OK) {
		*errOut = rc;
		return nullptr;
	}

	for (CacheEntry &e : gCache) {
		if (!e.valid) {
			e.valid       = true;
			e.rw_verified = false;
			e.bus         = static_cast<uint8_t>(bus);
			e.ppid        = static_cast<uint16_t>(ppid);
			e.apid        = ch.apid;
			e.owner       = ch.owner;
			*errOut       = 0;
			return &e;
		}
	}

	// Cache full: reuse slot 0 rather than failing lookups.
	static unsigned evictIdx = 0U;
	CacheEntry &slot = gCache[evictIdx++ % kCacheCap];
	slot.valid       = true;
	slot.rw_verified = false;
	slot.bus         = static_cast<uint8_t>(bus);
	slot.ppid        = static_cast<uint16_t>(ppid);
	slot.apid        = ch.apid;
	slot.owner       = ch.owner;
	*errOut          = 0;
	return &slot;
}

struct KnownPeriph {
	const char *name;
	uint32_t bus;
	uint32_t ppid;
};

constexpr KnownPeriph kKnownPeriphs[] = {
	{ "PON",          HES_SPMI_PON_BUS,          HES_SPMI_PON_PPID },
	{ "SDAM71",       HES_SPMI_SDAM71_BUS,       HES_SPMI_SDAM71_PPID },
	{ "Flash",        HES_SPMI_FLASH_BUS,        HES_SPMI_FLASH_PPID },
	{ "FanPWM",       HES_SPMI_FAN_PWM_BUS,      HES_SPMI_FAN_PWM_PPID },
	{ "FanPwmGpio9",  HES_SPMI_FAN_PWM_GPIO_BUS, HES_SPMI_FAN_PWM_GPIO_PPID },
	{ "FanFgGpio10",  HES_SPMI_FAN_FG_GPIO_BUS,  HES_SPMI_FAN_FG_GPIO_PPID },
	{ "FanPwrGpio11", HES_SPMI_FAN_PWR_GPIO_BUS, HES_SPMI_FAN_PWR_GPIO_PPID },
};

void censusWorker(void *, wait_result_t)
{
	unsigned polls = 0U;
	while (!hes_display_first_flip_seen() && polls++ < kFlipPolls)
		IOSleep(kFlipPollMs);

	IOLock *l = getLock();
	if (!l)
		return;
	IOLockLock(l);
	const int irc = ensureInitLocked();
	if (irc != 0) {
		IOLockUnlock(l);
		printf("HES SPMI: census skipped (init rc=%d)\n", irc);
		return;
	}
	const hes_spmi_info info = gInfo;
	IOLockUnlock(l);

	printf("HES SPMI: ver=0x%08x v8=%d bus0=%u bus1=%u\n",
	       info.version, info.is_v8 ? 1 : 0, info.bus0_count, info.bus1_count);

	for (const KnownPeriph &p : kKnownPeriphs) {
		uint32_t apid = 0U, owner = 0U;
		const int crc = hes_spmi_channel_info(p.bus, p.ppid, &apid, &owner);
		if (crc != 0) {
			printf("HES SPMI: %s b%u:0x%03x missing (rc=%d)\n", p.name, p.bus, p.ppid, crc);
			continue;
		}
		uint8_t type = 0U, sub = 0U, rev = 0U, sts = 0U;
		const int r0 = baldur_spmi_read8(p.bus, p.ppid, HES_PMIC_REG_PERPH_TYPE, &type);
		const int r1 = baldur_spmi_read8(p.bus, p.ppid, HES_PMIC_REG_PERPH_SUBTYPE, &sub);
		const int r2 = baldur_spmi_read8(p.bus, p.ppid, HES_PMIC_REG_REV2, &rev);
		const int r3 = baldur_spmi_read8(p.bus, p.ppid,
		                                 p.ppid == HES_SPMI_PON_PPID ? HES_PMIC_REG_INT_RT_STS : HES_PMIC_REG_STATUS1,
		                                 &sts);
		printf("HES SPMI: %s b%u:0x%03x apid=%u owner=%u type=%02x sub=%02x rev=%02x st=%02x rc=%d/%d/%d/%d\n",
		       p.name, p.bus, p.ppid, apid, owner, type, sub, rev, sts, r0, r1, r2, r3);
	}
}

} // namespace

extern "C" void hes_spmi_start(void)
{
	if (__atomic_exchange_n(&gStarted, 1U, __ATOMIC_ACQ_REL))
		return;
	uint32_t enabled = 1U;
	(void)PE_parse_boot_argn("hes-spmi", &enabled, sizeof(enabled));
	__atomic_store_n(&gEnabled, enabled != 0U ? 1U : 0U, __ATOMIC_RELEASE);
	if (enabled == 0U) {
		printf("HES SPMI: disabled via hes-spmi=0\n");
		return;
	}
	thread_t thread = THREAD_NULL;
	if (kernel_thread_start(&censusWorker, nullptr, &thread) == KERN_SUCCESS)
		thread_deallocate(thread);
	else
		printf("HES SPMI: census worker start failed\n");
}

extern "C" int hes_spmi_channel_info(uint32_t bus, uint32_t ppid, uint32_t *apid_out, uint32_t *owner_out)
{
	if (__atomic_load_n(&gEnabled, __ATOMIC_ACQUIRE) == 0U)
		return -ENODEV;
	IOLock *l = getLock();
	if (!l)
		return -ENOMEM;
	IOLockLock(l);
	int rc = ensureInitLocked();
	if (rc == 0) {
		CacheEntry *e = lookupOrResolveLocked(bus, ppid, false, &rc);
		if (e) {
			if (apid_out)
				*apid_out = e->apid;
			if (owner_out)
				*owner_out = e->owner;
		}
	}
	IOLockUnlock(l);
	return rc;
}

extern "C" int baldur_spmi_read8(uint32_t bus, uint32_t ppid, uint8_t reg, uint8_t *val_out)
{
	if (!val_out)
		return -EINVAL;
	if (__atomic_load_n(&gEnabled, __ATOMIC_ACQUIRE) == 0U)
		return -ENODEV;
	IOLock *l = getLock();
	if (!l)
		return -ENOMEM;
	IOLockLock(l);
	int rc = ensureInitLocked();
	if (rc == 0) {
		CacheEntry *e = lookupOrResolveLocked(bus, ppid, false, &rc);
		if (e)
			rc = hes_spmi_obs_read8(&kIo, &gInfo, e->apid, reg, val_out);
	}
	IOLockUnlock(l);
	return rc;
}

// Both write sizes use the same lock, EE0 check and observer/channel identity
// check. Keep WDATA, CMD and the complete status poll in one critical section.
static int writeValue(uint32_t bus, uint32_t ppid, uint8_t reg, uint16_t val, bool wide)
{
	if (wide && reg == 0xFFU)
		return -ERANGE;
	if (__atomic_load_n(&gEnabled, __ATOMIC_ACQUIRE) == 0U)
		return -ENODEV;
	IOLock *l = getLock();
	if (!l)
		return -ENOMEM;
	IOLockLock(l);
	int rc = ensureInitLocked();
	if (rc == 0)
		rc = ensureChnlsLocked();
	if (rc == 0) {
		CacheEntry *e = lookupOrResolveLocked(bus, ppid, true, &rc);
		if (e) {
			if (!e->rw_verified) {
				uint8_t type = 0U, sub = 0U;
				const int vrc = hes_spmi_verify_channel_identity(&kIo, &gInfo, e->apid, &type, &sub);
				if (vrc != HES_SPMI_OK) {
					printf("HES SPMI: write blocked b%u:0x%03x apid=%u identity mismatch rc=%d\n",
					       bus, ppid, e->apid, vrc);
					IOLockUnlock(l);
					return -EIO;
				}
				e->rw_verified = true;
			}
			rc = wide ? hes_spmi_chnl_write16le(&kIo, &gInfo, e->apid, reg, val) :
			            hes_spmi_chnl_write8(&kIo, &gInfo, e->apid, reg, static_cast<uint8_t>(val));
		}
	}
	IOLockUnlock(l);
	return rc;
}

extern "C" int baldur_spmi_write8(uint32_t bus, uint32_t ppid, uint8_t reg, uint8_t val)
{
	return writeValue(bus, ppid, reg, val, false);
}

extern "C" int baldur_spmi_write16le(uint32_t bus, uint32_t ppid, uint8_t reg, uint16_t val)
{
	return writeValue(bus, ppid, reg, val, true);
}
