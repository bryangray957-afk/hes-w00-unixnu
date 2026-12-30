/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#ifndef HES_SOCCP_GLINK_H
#define HES_SOCCP_GLINK_H

#include <stdint.h>
#include <stdbool.h>
#include "HesPowerProto.h"

#ifdef __cplusplus
extern "C" {
#endif

/* One worker owns the AP end of this link. All offsets are bytes. */
#define HES_SMEM_BYTES 0x200000U
enum hes_soccp_result {
	HES_SOCCP_ERROR = -1,
	HES_SOCCP_WAIT,
	HES_SOCCP_READY,
	HES_SOCCP_SAMPLE,
	HES_SOCCP_LOST
};

bool hes_soccp_init(volatile uint32_t *smem, uint32_t bytes, volatile uint32_t *ipcc,
                    volatile uint32_t *mutex3);
/* Only SAMPLE supplies a snapshot. Call periodically even between sweeps. */
enum hes_soccp_result hes_soccp_poll(uint64_t now_ms, struct hes_power_poll *out);

#ifdef __cplusplus
}
#endif
#endif
