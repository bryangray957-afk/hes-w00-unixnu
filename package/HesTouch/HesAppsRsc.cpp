// SPDX-License-Identifier: BSD-2-Clause-Patent
#include <IOKit/IODeviceMemory.h>
#include <IOKit/IOLib.h>
#include <IOKit/IOLocks.h>
#include "HesAppsRscProto.h"

namespace {
constexpr uint64_t kBase = UINT64_C(0x18920000);
constexpr uint32_t kBytes = 0x10000;
IOLock *gLock;
IOMemoryMap *gMapping;
volatile uint8_t *gRegisters;
hes_apps_rsc_owner gOwner;

bool read(void *, uint32_t off, uint32_t *value)
{
    if (!value || !gRegisters || (off & 3U) || off > kBytes - 4) return false;
    const auto *p = gRegisters + off;
#if defined(__aarch64__)
    uint32_t v;
    __asm__ volatile("ldr %w0, [%1]" : "=r"(v) : "r"(p) : "memory");
    __asm__ volatile("dsb ld" ::: "memory");
    *value = v;
#else
    *value = *reinterpret_cast<volatile const uint32_t *>(p);
#endif
    return true;
}

bool write(void *, uint32_t off, uint32_t value)
{
    if (!gRegisters || (off & 3U) || off > kBytes - 4) return false;
    auto *p = gRegisters + off;
#if defined(__aarch64__)
    __asm__ volatile("dsb sy" ::: "memory");
    __asm__ volatile("str %w0, [%1]" :: "r"(value), "r"(p) : "memory");
    __asm__ volatile("dsb sy" ::: "memory");
#else
    *reinterpret_cast<volatile uint32_t *>(p) = value;
#endif
    return true;
}
void delay(void *) { IODelay(10); }

IOLock *lockGet()
{
    auto *lock = __atomic_load_n(&gLock, __ATOMIC_ACQUIRE);
    if (lock) return lock;
    auto *candidate = IOLockAlloc();
    if (!candidate) return nullptr;
    if (__atomic_compare_exchange_n(&gLock, &lock, candidate, false,
                                    __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) return candidate;
    IOLockFree(candidate);
    return lock;
}

bool map()
{
    if (gMapping) return gRegisters != nullptr;
    auto *memory = IODeviceMemory::withRange(kBase, kBytes);
    auto *mapping = memory ? memory->map(kIOMapAnywhere | kIOMapInhibitCache) : nullptr;
    OSSafeReleaseNULL(memory);
    if (!mapping || !mapping->getVirtualAddress() || mapping->getLength() < kBytes) {
        OSSafeReleaseNULL(mapping);
        return false;
    }
    // Retain the one mapping and owner for delayed completions after timeout.
    gMapping = mapping;
    gRegisters = reinterpret_cast<volatile uint8_t *>(gMapping->getVirtualAddress());
    return true;
}
}

extern "C" hes_apps_rsc_result hes_apps_rsc_vote(
    const uint32_t *addresses, const uint32_t *values, unsigned count)
{
    auto *lock = lockGet();
    if (!lock) return HES_APPS_RSC_IO;
    IOLockLock(lock);
    const hes_apps_rsc_io io = {nullptr, read, write, delay};
    const auto result = map() ? hes_apps_rsc_transaction(&gOwner, &io, addresses, values, count)
                              : HES_APPS_RSC_IO;
    IOLockUnlock(lock);
    return result;
}
