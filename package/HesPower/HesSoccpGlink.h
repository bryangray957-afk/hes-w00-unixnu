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
#define HES_SMEM_BYTES       0x200000U
#define HES_SOCCP_MAX_PACKET 640U

typedef void (*hes_soccp_state_fn)(void *ctx, bool up);
typedef void (*hes_soccp_rx_fn)(void *ctx, const uint8_t *data, uint32_t len);

enum hes_soccp_result {
	HES_SOCCP_ERROR = -1,
	HES_SOCCP_WAIT,
	HES_SOCCP_READY,
	HES_SOCCP_SAMPLE,
	HES_SOCCP_LOST
};

bool hes_soccp_init(volatile uint32_t *smem, uint32_t bytes, volatile uint32_t *ipcc,
                    volatile uint32_t *mutex3);
/* Register one auxiliary owner client (e.g. UCSI 32779) on the shared link. */
bool hes_soccp_set_client(uint32_t owner, hes_soccp_state_fn on_state,
                          hes_soccp_rx_fn on_rx, void *ctx);
void hes_soccp_set_battmgr_enabled(bool enabled);
/* Opt-in read-only Honor gauge GET. Configure immediately after init, before
 * the first poll. A timed-out OEM query is never retried on the same channel. */
void hes_soccp_set_gauge_enabled(bool enabled);
bool hes_soccp_is_up(void);
/* Returns 0 on queued, -1 on invalid/down/oversize, -2 on temporary backpressure
 * (e.g. no free remote intent large enough). One outstanding INTENT_REQ is
 * shared by scalar, gauge and auxiliary senders and expires with bounded
 * backoff. ACKs alone do not grant a buffer. A successful DATA is never replayed
 * by the transport. Call from the owner worker after its current poll. */
int hes_soccp_send_raw(const void *data, uint32_t len);
/* Only SAMPLE supplies a snapshot. Call periodically even between sweeps. */
enum hes_soccp_result hes_soccp_poll(uint64_t now_ms, struct hes_power_poll *out);

#ifdef __cplusplus
}
#endif
#endif
