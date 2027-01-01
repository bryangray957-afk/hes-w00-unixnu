// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "HesWcn7850SmmuClaim.h"
#include "HesOwnedWifiArena.h"

bool hes_wcn_smmu_claim(HesAppsSmmuGuard &guard, const hes_wcn_pcie_io *io,
    hes_wcn_smmu_census *workspace, hes_wcn_smmu_plan *out)
{
    HesAppsSmmuClaimState existing;
    hes_apps_smmu_resources held{};
    if (!guard || !out || !workspace || !io || !io->read ||
        !guard.state(HesAppsSmmuClient::Wifi, &existing) || existing != HesAppsSmmuClaimState::Free ||
        !guard.snapshot(&held)) return false;
    HesOwnedWifiView arena{};
    if (!hes_wifi_owned_view(&arena)) return false;
    hes_wcn_smmu_exclusions exclusions{};
    for (unsigned i = 0; i < 2; ++i) {
        exclusions.reserved[i] = held.banks[i];
        exclusions.streams[i] = held.streams[i];
    }
    for (unsigned i = 0; i < 4; ++i) exclusions.used_asids[i] = held.asids[i];
    hes_wcn_smmu_plan plan{};
    if (!hes_wcn_smmu_census_read(io, workspace) ||
        hes_wcn_smmu_choose(workspace, &exclusions, arena.ttbr0, &plan) != HES_WCN_SMMU_CHOSEN)
        return false;
    hes_apps_smmu_resources requested{};
    for (unsigned slot : plan.stream) requested.streams[slot / 64] |= UINT64_C(1) << (slot % 64);
    const auto &context = plan.reservation.context;
    requested.banks[context.bank / 64] = UINT64_C(1) << (context.bank % 64);
    requested.asids[context.asid / 64] = UINT64_C(1) << (context.asid % 64);
    if (!guard.claim(HesAppsSmmuClient::Wifi, requested)) return false;
    *out = plan;
    return true;
}
