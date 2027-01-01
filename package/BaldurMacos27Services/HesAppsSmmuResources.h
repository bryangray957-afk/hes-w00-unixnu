// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <stdint.h>

/* Software-held resources, including entries whose hardware state is
 * disabled or uncertain. Hardware census exclusions are additional. */
struct hes_apps_smmu_resources {
    uint64_t streams[2], banks[2], asids[4];
};
