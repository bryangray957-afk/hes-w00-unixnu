// SPDX-License-Identifier: BSD-2-Clause-Patent
#include "HesAppsSmmu.h"

namespace {
constexpr unsigned kClients = 3;
struct Claim {
    hes_apps_smmu_resources resources{};
    HesAppsSmmuClaimState state = HesAppsSmmuClaimState::Free;
} claims[kClients];
Claim *get(HesAppsSmmuClient client) {
    const auto n = static_cast<unsigned>(client);
    return n < kClients ? claims + n : nullptr;
}
bool overlap(const hes_apps_smmu_resources &a, const hes_apps_smmu_resources &b) {
    for (unsigned i = 0; i < 2; ++i)
        if ((a.streams[i] & b.streams[i]) || (a.banks[i] & b.banks[i])) return true;
    for (unsigned i = 0; i < 4; ++i) if (a.asids[i] & b.asids[i]) return true;
    return false;
}
}

bool HesAppsSmmuGuard::snapshot(hes_apps_smmu_resources *out) const {
    if (!acquired || !out) return false;
    hes_apps_smmu_resources result{};
    for (const auto &c : claims) {
        for (unsigned i = 0; i < 2; ++i) {
            result.streams[i] |= c.resources.streams[i];
            result.banks[i] |= c.resources.banks[i];
        }
        for (unsigned i = 0; i < 4; ++i) result.asids[i] |= c.resources.asids[i];
    }
    *out = result;
    return true;
}
bool HesAppsSmmuGuard::state(HesAppsSmmuClient client, HesAppsSmmuClaimState *out) const {
    const auto *c = get(client);
    if (!acquired || !c || !out) return false;
    *out = c->state; return true;
}
bool HesAppsSmmuGuard::claim(HesAppsSmmuClient client, const hes_apps_smmu_resources &r) const {
    auto *c = get(client);
    if (!acquired || !c || c->state != HesAppsSmmuClaimState::Free ||
        !(r.streams[0] | r.streams[1]) || !(r.banks[0] | r.banks[1]) ||
        !(r.asids[0] | r.asids[1] | r.asids[2] | r.asids[3])) return false;
    for (const auto &other : claims) if (overlap(r, other.resources)) return false;
    c->resources = r; c->state = HesAppsSmmuClaimState::Claimed; return true;
}
bool HesAppsSmmuGuard::begin(HesAppsSmmuClient client) const {
    auto *c = get(client);
    if (!acquired || !c || c->state != HesAppsSmmuClaimState::Claimed) return false;
    c->state = HesAppsSmmuClaimState::Installing; return true;
}
bool HesAppsSmmuGuard::activate(HesAppsSmmuClient client) const {
    auto *c = get(client);
    if (!acquired || !c || c->state != HesAppsSmmuClaimState::Installing) return false;
    c->state = HesAppsSmmuClaimState::Active; return true;
}
bool HesAppsSmmuGuard::cancel(HesAppsSmmuClient client) const {
    auto *c = get(client);
    if (!acquired || !c || c->state != HesAppsSmmuClaimState::Claimed) return false;
    *c = {}; return true;
}
bool HesAppsSmmuGuard::quarantine(HesAppsSmmuClient client) const {
    auto *c = get(client);
    if (!acquired || !c || c->state == HesAppsSmmuClaimState::Free ||
        c->state == HesAppsSmmuClaimState::Claimed) return false;
    c->state = HesAppsSmmuClaimState::Quarantined; return true;
}
bool HesAppsSmmuGuard::retire(HesAppsSmmuClient client) const {
    auto *c = get(client);
    if (!acquired || !c || (c->state != HesAppsSmmuClaimState::Installing &&
        c->state != HesAppsSmmuClaimState::Active)) return false;
    *c = {}; return true;
}
