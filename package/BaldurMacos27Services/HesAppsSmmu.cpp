// SPDX-License-Identifier: BSD-2-Clause-Patent
#include <IOKit/IOLocks.h>
#include "HesAppsSmmu.h"

namespace {
IOLock *gAppsSmmuLock;
}

extern "C" bool hes_apps_smmu_acquire()
{
    auto *lock = __atomic_load_n(&gAppsSmmuLock, __ATOMIC_ACQUIRE);
    if (!lock) {
        auto *candidate = IOLockAlloc();
        if (!candidate) return false;
        if (__atomic_compare_exchange_n(&gAppsSmmuLock, &lock, candidate, false,
                                        __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE))
            lock = candidate;
        else
            IOLockFree(candidate);
    }
    IOLockLock(lock);
    return true;
}

extern "C" void hes_apps_smmu_release()
{
    // The one published lock is retained for the lifetime of the kernel.
    IOLockUnlock(__atomic_load_n(&gAppsSmmuLock, __ATOMIC_ACQUIRE));
}
