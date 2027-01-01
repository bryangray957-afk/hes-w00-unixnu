/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#ifndef HES_WCN7850_FW_H
#define HES_WCN7850_FW_H

#include "HesWcn7850Qmi.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Externally authenticated kiwi_v2 images, already pinned at their IOVAs.
 * The M3 image is opaque. The AMSS profile supports one complete ELF file,
 * not split segments. No allocation, cache maintenance or MMIO here. */
struct hes_wcn_image {
	const uint8_t *data;
	size_t size;
	uint64_t dma;
};

struct hes_wcn_fw_layout {
	struct hes_wcn_image amss, m3;
	uint8_t *vectors;
	size_t vector_cap;
	uint64_t vector_dma;
	uint32_t sequence;
};

struct hes_wcn_fw_plan {
	struct hes_wcn_image amss, m3;
	struct hes_wcn_bhi bhi, bhie;
	size_t chunks;
};

bool hes_wcn_fw_validate(const uint8_t *src, size_t len);
bool hes_wcn_fw_prepare(const struct hes_wcn_fw_layout *layout, struct hes_wcn_fw_plan *out);
bool hes_wcn_fw_chunk(const struct hes_wcn_fw_plan *plan, size_t index, struct hes_wcn_image *out);

enum hes_wcn_ring_id {
	HES_RING_COMMAND, HES_RING_CONTROL_EVENT, HES_RING_DATA_EVENT,
	HES_RING_TX, HES_RING_RX, HES_RING_COUNT
};

#define HES_MHI_COMMAND_ENTRIES 128U
#define HES_MHI_CONTROL_ENTRIES 32U
#define HES_MHI_DATA_ENTRIES    256U

struct hes_wcn_runtime {
	enum hes_wcn_mhi_state state;
	struct hes_wcn_ring rings[HES_RING_COUNT];
	uint32_t starting; /* one outstanding START_CH */
	bool tx_started, rx_started, mission;
	uint16_t tx_bytes, rx_bytes; /* one outstanding datagram per direction */
	struct hes_wcn_qmi qmi; /* owns the single pending IPCR transaction */
};

/* Host shadows. Caller serializes operations and publishes successful TREs
 * before ringing the returned doorbells. An event ring is device-produced.
 * rt must be zero-initialized before its first init or have been explicitly
 * drained/retired so its qmi member is fresh (hes_wcn_qmi_fresh). fw_init
 * refuses to memset over live grants, a pending QMI RPC or retained readiness
 * state; callers must quiesce and retire that ownership before reinitializing. */
bool hes_wcn_fw_init(struct hes_wcn_runtime *rt, const struct hes_wcn_fw_plan *plan,
                     const struct hes_wcn_ring rings[HES_RING_COUNT]);
bool hes_wcn_fw_transition(struct hes_wcn_runtime *rt, uint32_t mhi_status);
bool hes_wcn_fw_start(struct hes_wcn_runtime *rt, uint32_t channel,
                      uint8_t *tre, size_t cap, struct hes_wcn_post *out);
bool hes_wcn_fw_transfer(struct hes_wcn_runtime *rt, uint32_t channel,
                         uint64_t dma, size_t len, uint8_t *tre, size_t cap,
                         struct hes_wcn_post *out);
enum hes_wcn_completion_kind {
	HES_WCN_COMPLETE_COMMAND, HES_WCN_COMPLETE_TX, HES_WCN_COMPLETE_RX,
	HES_WCN_NOTIFY_STATE, HES_WCN_NOTIFY_EE
};
struct hes_wcn_completion {
	enum hes_wcn_completion_kind kind;
	uint32_t channel, bytes, value;
	uint64_t recycle_db;
};
/* Control events use ER0, IPCR completions ER1. producer is the device's
 * next event pointer. Command completions identify the submitted command
 * by its pointer, not an event CHID (which is reserved for this type).
 * Unsupported states, failed completions and invalid lengths fail closed
 * without consuming either ring. Callers must quiesce DMA on failure. */
bool hes_wcn_fw_event(struct hes_wcn_runtime *rt, enum hes_wcn_ring_id er,
                      uint64_t producer, const uint8_t *event, size_t len,
                      struct hes_wcn_completion *out);

struct hes_wcn_ipcr {
	void *ctx;
	uint8_t *tx, *rx;
	size_t tx_cap, rx_cap;
	/* Synchronous IPCR exchange, returns the matching QMI reply's byte count.
	 * Supported asynchronous indications interleaved before that reply are
	 * retained in the transport's bounded queue instead of being discarded
	 * or applied before the reply; hes_wcn_fw_wlfw() dispatches them only
	 * after the relevant positive reply and in the source-backed phase. */
	size_t (*exchange)(void *, struct hes_wcn_runtime *, size_t tx_bytes);
	/* Return one supported zero-transaction indication (including one that
	 * raced an earlier reply and was retained by the transport) in io->rx,
	 * while no request is outstanding. Returns its byte count, or zero on
	 * timeout/error. Fw applies it through hes_wcn_qmi_indication() only in
	 * the source-backed waiting phase. Grants are retained on every failure
	 * path and are released only by hes_wcn_qmi_retire_memory() after DMA
	 * quiesce. */
	size_t (*receive)(void *, struct hes_wcn_runtime *);
};

/* The initial RX datagram is QRTR NEW_SERVER. The transport handles
 * unrelated traffic and QRTR flow control outside the handshake. Ordinary
 * RPC completion never substitutes for FW_MEM_READY or FW_READY. */
bool hes_wcn_fw_wlfw(struct hes_wcn_runtime *rt, const struct hes_wcn_qmi_config *config,
                     const struct hes_wcn_ipcr *io, size_t server_len);

#ifdef __cplusplus
}
#endif
#endif
