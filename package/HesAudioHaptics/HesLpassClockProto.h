/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#ifndef HES_LPASS_CLOCK_PROTO_H
#define HES_LPASS_CLOCK_PROTO_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Absolute CBCR physical addresses. Zero means the branch is unverified. */
struct hes_lpass_clocks {
	uint32_t aon_cbcr, core_cbcr;
	uint32_t swr_rx_cbcr, swr_tx_cbcr;
};

typedef bool (*hes_lpass_read32)(void *ctx, uint32_t pa, uint32_t *value);

/* Sample AON, core and only the requested link, in order. The board must
 * qualify the addresses and repeat this check before each SWR load. */
bool hes_lpass_link_running(const struct hes_lpass_clocks *clocks, uint32_t base,
                            hes_lpass_read32 read32, void *ctx);

#ifdef __cplusplus
}
#endif
#endif
