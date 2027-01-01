// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once

// Sleepable, nonrecursive lock shared by the Apps SMMU stream-table users.
// Hold from the first allocation/ownership snapshot through final readback.
// Thread context only; never hold across device DMA or a firmware handshake.
extern "C" bool hes_apps_smmu_acquire();
extern "C" void hes_apps_smmu_release();

class HesAppsSmmuGuard {
    bool acquired;
public:
    HesAppsSmmuGuard(): acquired(hes_apps_smmu_acquire()) {}
    ~HesAppsSmmuGuard() { if (acquired) hes_apps_smmu_release(); }
    explicit operator bool() const { return acquired; }
    HesAppsSmmuGuard(const HesAppsSmmuGuard &) = delete;
    HesAppsSmmuGuard &operator=(const HesAppsSmmuGuard &) = delete;
};
