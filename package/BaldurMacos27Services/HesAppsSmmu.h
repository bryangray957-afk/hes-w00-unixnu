// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include "HesAppsSmmuResources.h"

enum class HesAppsSmmuClient: unsigned { Touch, Usb, Wifi };
enum class HesAppsSmmuClaimState: unsigned { Free, Claimed, Installing, Active, Quarantined };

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
    // All methods require this acquired guard; records outlive the guard.
    bool snapshot(hes_apps_smmu_resources *out) const;
    bool state(HesAppsSmmuClient, HesAppsSmmuClaimState *out) const;
    bool claim(HesAppsSmmuClient, const hes_apps_smmu_resources &) const;
    bool begin(HesAppsSmmuClient) const; // before the first hardware write
    bool activate(HesAppsSmmuClient) const; // after complete final readback
    bool cancel(HesAppsSmmuClient) const; // only before begin
    bool quarantine(HesAppsSmmuClient) const; // retain uncertain resources
    // Caller has quiesced every stream and verified route removal, context
    // disable and context TLB synchronization. Quarantine cannot be retired.
    bool retire(HesAppsSmmuClient) const;
    HesAppsSmmuGuard(const HesAppsSmmuGuard &) = delete;
    HesAppsSmmuGuard &operator=(const HesAppsSmmuGuard &) = delete;
};
