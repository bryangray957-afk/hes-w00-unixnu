// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <stddef.h>
#include <stdint.h>

// Backing for the pinned Honor Ath12k adapter. Initialization allocates only
// owned, pinned Normal-NC memory; it does not program a device or SMMU.
// No production startup path calls this until the shared hardware owner is
// integrated. The legacy MHI Stage and this arena must not own one radio.
struct HesOwnedWifiView {
    uint8_t *base;
    uint64_t physical, iova, ttbr0;
    size_t bytes, tableBytes;
    uint32_t used, peak;
};

bool hes_wifi_owned_init();
// Snapshot lock order, when both are needed: shared SMMU guard -> arena lock.
// Arena functions never acquire the shared guard. Initialize before taking
// that guard; the view only snapshots retained backing and never allocates.
bool hes_wifi_owned_view(HesOwnedWifiView *out);
void *hes_wifi_owned_alloc(size_t bytes, uint64_t *iova);
void hes_wifi_owned_free(void *allocation);
uint64_t hes_wifi_owned_map(void *address, size_t bytes);
bool hes_wifi_owned_sync(uint64_t iova, size_t bytes);

// There is deliberately no release API: once published, both allocations
// remain pinned even after failed/uncertain device teardown. The reserved
// first page is the DesignWare MSI sink; it cannot be allocated or mapped
// through the data allocator. Hardware ownership is a separate operation.
