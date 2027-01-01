// SPDX-License-Identifier: BSD-2-Clause-Patent
#include <IOKit/IODeviceMemory.h>
#include <IOKit/IOLib.h>
#include <IOKit/IOLocks.h>
#include "HesAppsGcc.h"
#include "../HesUsbHost/HesHonorMmio.h"

namespace {
IOLock *ownerLock;
IOMemoryMap *ownerMap;
heshonor::Page<true> words;
bool uncertain;
uint32_t allowed(uint32_t offset)
{
    switch (offset) {
    case 0x52000: return (1u << 12) | (1u << 15) | (1u << 16) | (1u << 19) | (1u << 22);
    case 0x52008: return 0x7f | (15u << 18) | (1u << 24);
    case 0x52018: return 1u << 31;
    default: return 0;
    }
}
IOLock *lock()
{
    auto *p = __atomic_load_n(&ownerLock, __ATOMIC_ACQUIRE);
    if (!p) {
        auto *candidate = IOLockAlloc();
        if (!candidate) return nullptr;
        if (__atomic_compare_exchange_n(&ownerLock, &p, candidate, false,
                                        __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) p = candidate;
        else IOLockFree(candidate);
    }
    return p;
}
bool map()
{
    if (words) return true;
    IODeviceMemory *memory = IODeviceMemory::withRange(0x00150000, 0x4000);
    auto *p = memory ? memory->map(kIOMapAnywhere | kIOMapInhibitCache) : nullptr;
    OSSafeReleaseNULL(memory);
    if (!p || p->getLength() < 0x4000 || !p->getVirtualAddress()) {
        OSSafeReleaseNULL(p); return false;
    }
    ownerMap = p;
    words = heshonor::Page<true>(reinterpret_cast<volatile uint32_t *>(
        ownerMap->getVirtualAddress() + 0x2000), 7);
    return true;
}
}
extern "C" bool hes_apps_gcc_vote_or(uint32_t offset, uint32_t bits)
{
    const uint32_t mask = allowed(offset);
    if (!mask || !bits || (bits & ~mask)) return false;
    auto *mutex = lock();
    if (!mutex) return false;
    IOLockLock(mutex);
    bool ok = !uncertain && map();
    if (ok) {
        const unsigned i = (offset - 0x52000) / 4;
        const uint32_t before = words[i];
        ok = before != UINT32_MAX;
        if (ok && (before & bits) != bits) {
            words[i] = before | bits;
            const uint32_t after = words[i];
            // Retained votes are monotonic across all participating owners.
            ok = after != UINT32_MAX && (after & (before | bits)) == (before | bits);
            if (!ok) uncertain = true;
        }
    }
    IOLockUnlock(mutex);
    return ok;
}
