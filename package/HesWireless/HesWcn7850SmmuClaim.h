// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include "HesWcn7850SmmuPlan.h"
#include "../BaldurMacos27Services/HesAppsSmmu.h"

// Read-only live census -> shared-registry exclusions -> choice -> software
// claim, in one acquired guard scope. No device writes or DMA grant. The
// platform must exclusively own and quiesce WCN before using a chosen plan
// for installation, and supply the owned immutable pinned NC table's ttbr0.
// workspace belongs to this caller and must be off-stack. out is unchanged
// on refusal; successful claim must be cancelled before begin, installed
// under the same guard, or retained. Releasing the guard retains the claim.
bool hes_wcn_smmu_claim(HesAppsSmmuGuard &, const hes_wcn_pcie_io *,
    hes_wcn_smmu_census *workspace, uint64_t ttbr0, hes_wcn_smmu_plan *out);
