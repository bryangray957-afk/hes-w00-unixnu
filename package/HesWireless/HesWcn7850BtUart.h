/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#ifndef HES_WCN7850_BT_UART_H
#define HES_WCN7850_BT_UART_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "HesWcn7850Hw.h"

#ifdef __cplusplus
extern "C" {
#endif

#define HES_WCN_GCC_QUP3    (HES_WCN_GCC_BASE + 0x233f0U)
#define HES_WCN_GCC_SE5     (HES_WCN_GCC_BASE + 0xa8630U)
#define HES_WCN_BT_EVENT_BYTES 7U
/* Maximum H4 event including its 3-byte header, plus up to one 4-byte FIFO
 * word of carry from the following event. */
#define HES_WCN_BT_STREAM_BYTES (3U + UINT8_MAX)
#define HES_WCN_BT_RX_CARRY_BYTES (HES_WCN_BT_STREAM_BYTES + 4U)

/* Physical 32-bit register callbacks. Census needs only read and never
 * consumes FIFO data. sleep_ms is required for the bounded active probe. */
struct hes_wcn_bt_io {
	void *ctx;
	bool (*read)(void *, uint64_t, uint32_t *);
	bool (*write)(void *, uint64_t, uint32_t);
	void (*sleep_ms)(void *, unsigned);
};

struct hes_wcn_bt_census {
	bool wrapper_on, se_on, uart, ready;
	uint32_t version, firmware, status, m_clk, s_clk, dma, tx_fifo, rx_fifo;
};

struct hes_wcn_bt_complete {
	uint8_t ncmd, status;
};

/* Zero-initialize before feeding bytes. The stream accepts an arbitrary
 * prefix, while the single-event decoder requires exactly one event. */
struct hes_wcn_bt_stream {
	uint8_t bytes[HES_WCN_BT_EVENT_BYTES];
	size_t used;
};

size_t hes_wcn_bt_wake(uint8_t *dst, size_t cap);
bool hes_wcn_bt_reset_complete(const uint8_t *src, size_t len, struct hes_wcn_bt_complete *out);
bool hes_wcn_bt_feed(struct hes_wcn_bt_stream *parser, uint8_t byte,
                     struct hes_wcn_bt_complete *out);
bool hes_wcn_bt_census_read(const struct hes_wcn_bt_io *io, struct hes_wcn_bt_census *out);

enum hes_wcn_bt_result {
	HES_BT_SKIPPED, HES_BT_IO_ERROR, HES_BT_TIMEOUT, HES_BT_COMPLETE
};

/* On COMPLETE the controller's HCI status is in out, including failures.
 * Exclusive access to an already configured SE5 is required. */
enum hes_wcn_bt_result hes_wcn_bt_reset_probe(const struct hes_wcn_bt_io *io,
                                              struct hes_wcn_bt_complete *out);

/* Mode 3 only. Exclusive, preconfigured FIFO UART. Send one H4 command
 * and consume one H4 event, with a rate change in between if needed.
 * hes_wcn_bt_uart_event keeps the legacy single-event contract: one FIFO
 * word must not contain bytes beyond the returned event. Combined setup uses
 * the stateful stream below so coalesced FIFO words preserve carry bytes. */
bool hes_wcn_bt_uart_send(const struct hes_wcn_bt_io *io, const uint8_t *cmd, size_t len);
size_t hes_wcn_bt_uart_event(const struct hes_wcn_bt_io *io, uint8_t *dst, size_t cap);

/* Per-session bounded H4 event stream over a flat RX byte FIFO. Bytes read
 * past one complete event stay in this caller-owned carry for the next call;
 * word boundaries may split or coalesce events arbitrarily. Any I/O, frame,
 * capacity or timeout failure poisons the session: subsequent calls return 0
 * rather than resynchronizing. No global state, padding or fabricated events. */
struct hes_wcn_bt_rx {
	uint8_t carry[HES_WCN_BT_RX_CARRY_BYTES];
	size_t used;
	bool poisoned;
};
void hes_wcn_bt_rx_init(struct hes_wcn_bt_rx *rx);
size_t hes_wcn_bt_uart_event_stream(const struct hes_wcn_bt_io *io,
                                    struct hes_wcn_bt_rx *rx,
                                    uint8_t *dst, size_t cap);

#ifdef __cplusplus
}
#endif
#endif
