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

/* Caller-owned, exclusive FIFO UART lifecycle for the setup baud switch.
 * The platform must hold clocks, the fixed parent, pins and interrupt/issue
 * ownership for the entire session. init only reads an inherited ready UART;
 * it does not establish that ownership or enable clocks. Start from zero and
 * never reinitialize a live or failed session. The copied I/O context must
 * outlive the session. No FIFO data is discarded, no clock/IRQ-enable writes.
 * stop requires TX already drained. Any RX data or missing cancel completion
 * fails closed. A timeout attempts a bounded abort for containment but never
 * authorizes a baud switch. Once stop begins writing, failure keeps RFR
 * blocked where I/O permits; failed read-only preconditions do not write.
 * quiesced records confirmed hardware inactivity, not assumed recovery. */
enum hes_wcn_bt_uart_phase {
	HES_BT_UART_UNINIT, HES_BT_UART_RUNNING, HES_BT_UART_STOPPED, HES_BT_UART_FAILED
};
struct hes_wcn_bt_uart_session {
	struct hes_wcn_bt_io io;
	uint32_t rx_command, rfr;
	enum hes_wcn_bt_uart_phase phase;
	bool quiesced;
};
bool hes_wcn_bt_uart_init(struct hes_wcn_bt_uart_session *uart,
                          const struct hes_wcn_bt_io *io);
/* These signatures can be used directly as Stage owner lifecycle hooks,
 * with ctx pointing at the initialized session. Serialize all calls. */
bool hes_wcn_bt_uart_stop(void *ctx);
bool hes_wcn_bt_uart_restart(void *ctx);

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
