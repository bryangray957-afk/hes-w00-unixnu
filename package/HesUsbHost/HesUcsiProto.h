/* SPDX-License-Identifier: BSD-2-Clause-Patent */
/*
 * Clean-room UCSI 1.2/2.0 client state machine over Qualcomm PMIC GLINK
 * (owner 32779) for single-port HES-W00 USB-C role and power tracking.
 *
 * Pure protocol logic: no MMIO, no locks, no sleeps. The caller feeds RX
 * packets and 20 ms ticks and transmits any returned bytes.
 */
#ifndef HES_UCSI_PROTO_H
#define HES_UCSI_PROTO_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "HesUsbHostProto.h"

#ifdef __cplusplus
extern "C" {
#endif

#define HES_UCSI_OWNER         32779u
#define HES_UCSI_V1_BUF        48u
#define HES_UCSI_V2_BUF        528u
#define HES_UCSI_MAX_MSG       (12u + HES_UCSI_V2_BUF + 4u)
#define HES_UCSI_MAX_CONNS     4u

#define HES_UCSI_OP_READ       0x11u
#define HES_UCSI_OP_WRITE      0x12u
#define HES_UCSI_OP_NOTIFY     0x13u

#define HES_UCSI_TIMEOUT_TICKS 150u
#define HES_UCSI_BUSY_GRACE    100u
#define HES_UCSI_MAX_RECOVER   3u

enum hes_ucsi_state {
	HES_UCSI_IDLE = 0,
	HES_UCSI_FIRST_READ,
	HES_UCSI_CLEAR_RESET,
	HES_UCSI_RESET,
	HES_UCSI_ENABLE_MIN,
	HES_UCSI_ACK_ENABLE_MIN,
	HES_UCSI_GET_CAP,
	HES_UCSI_ACK_GET_CAP,
	HES_UCSI_GET_CONN_CAP,
	HES_UCSI_ACK_GET_CONN_CAP,
	HES_UCSI_GET_INIT_STATUS,
	HES_UCSI_ACK_INIT_STATUS,
	HES_UCSI_ENABLE_FULL,
	HES_UCSI_ACK_ENABLE_FULL,
	HES_UCSI_POST_READ,
	HES_UCSI_READY,
	HES_UCSI_IND_READ,
	HES_UCSI_ACK_STALE_CC,
	HES_UCSI_ASK_STATUS,
	HES_UCSI_ACK_STATUS,
	HES_UCSI_ACK_CHANGE,
	HES_UCSI_SET_UOR_HOST,
	HES_UCSI_ACK_UOR_HOST,
	HES_UCSI_CANCEL,
	HES_UCSI_ACK_CANCEL,
	HES_UCSI_GET_ERR_STATUS,
	HES_UCSI_ACK_ERR_STATUS,
	HES_UCSI_FAILED
};

struct hes_ucsi_conn {
	bool valid;
	uint32_t raw_status;
	struct hes_ucsi_status decoded;
};

struct hes_ucsi_client {
	enum hes_ucsi_state state;
	enum hes_ucsi_state cancel_next;
	enum hes_ucsi_state err_resume;
	uint32_t buffer_bytes;
	uint32_t version;
	uint16_t features;
	uint16_t last_error;
	uint32_t last_cci;
	uint8_t num_connectors;
	uint8_t init_conn;
	uint8_t change_conn;
	bool awaiting_rx;
	bool notify_pending;
	bool change_pending;
	bool change_read;
	bool ready;
	bool cmd_had_error;
	bool cmd_need_err;
	bool host_role_pending;
	bool host_role_requested;
	bool host_role_error;
	uint32_t wait_ticks;
	uint32_t busy_ticks;
	uint32_t retries;
	uint32_t recoveries;
	uint32_t changes;
	uint32_t errors;
	uint32_t connection_generation;
	struct hes_ucsi_conn conns[HES_UCSI_MAX_CONNS + 1u];
};

/* Starts the UCSI state machine and emits the initial 12-byte READ request. */
size_t hes_ucsi_init(struct hes_ucsi_client *u, uint8_t *tx_out, size_t tx_cap);

/* Feeds one validated PMIC GLINK message for HES_UCSI_OWNER. Returns TX bytes. */
size_t hes_ucsi_on_rx(struct hes_ucsi_client *u, const uint8_t *rx, size_t rx_len,
                      uint8_t *tx_out, size_t tx_cap);

/* Call once per ~20 ms tick. Handles timeouts, CANCEL recovery, and deferred NOTIFY/UOR. */
size_t hes_ucsi_on_tick(struct hes_ucsi_client *u, uint8_t *tx_out, size_t tx_cap);

/* Requests a UCSI SET_UOR(DFP/Host) swap on connector 1 once ready. */
bool hes_ucsi_request_host_role(struct hes_ucsi_client *u);

bool hes_ucsi_needs_fast_poll(const struct hes_ucsi_client *u);

#ifdef __cplusplus
}
#endif
#endif /* HES_UCSI_PROTO_H */
