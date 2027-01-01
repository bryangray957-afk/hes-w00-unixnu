/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#ifndef HES_WCN7850_TRANSPORT_H
#define HES_WCN7850_TRANSPORT_H

#include "HesWcn7850Fw.h"

#ifdef __cplusplus
extern "C" {
#endif

#define HES_WCN_IPCR_CAP 0x3c00U
#define HES_WCN_CONTEXT_BYTES 44U
#define HES_WCN_MAX_CHANNELS 128U
#define HES_WCN_OPEN_TIMEOUT_MS 10000U
#define HES_WCN_EXCHANGE_TIMEOUT_MS 2000U
/* Bounded retention for supported zero-transaction indications that race an
 * outstanding request/reply barrier. A supported REQUEST_MEM with 52 maximal
 * segments and a maximal compact QRTR header fits in 2112 bytes. */
#define HES_WCN_IND_QUEUE 4U
#define HES_WCN_IND_MAX 2112U

/* All device references belong to one pinned, exclusively mapped arena.
 * Each region starts on a 4K boundary. Ring regions follow ring-id order. */
enum hes_wcn_dma_region {
	HES_DMA_AMSS, HES_DMA_M3, HES_DMA_VECTORS, HES_DMA_CHANNEL_CONTEXTS,
	HES_DMA_EVENT_CONTEXTS, HES_DMA_COMMAND_CONTEXT, HES_DMA_COMMAND_RING,
	HES_DMA_CONTROL_RING, HES_DMA_DATA_RING, HES_DMA_TX_RING, HES_DMA_RX_RING,
	HES_DMA_TX_BUFFER, HES_DMA_RX_BUFFER, HES_DMA_CONTROL_BUFFER, HES_DMA_COUNT
};
struct hes_wcn_dma_slice { uint32_t offset, bytes; };
struct hes_wcn_dma_layout {
	uint64_t base;
	uint32_t bytes;
	struct hes_wcn_dma_slice region[HES_DMA_COUNT];
	struct hes_wcn_ring rings[HES_RING_COUNT];
};
bool hes_wcn_dma_plan(size_t amss_bytes, size_t m3_bytes, uint64_t base,
                       struct hes_wcn_dma_layout *out);

struct hes_wcn_transport_io {
	void *ctx;
	/* Nonblocking, bounded, ordered device access. Publish the already
	 * updated WP and host writes before MMIO, using the arena's cache policy.
	 * Stage uses Normal NC plus barriers; never clean its shared cache lines. */
	bool (*doorbell)(void *, enum hes_wcn_ring_id, uint64_t);
	/* Nonblocking. Acquire the chosen event context/ring and completed RX
	 * before returning the device's next-event pointer. Empty is
	 * a successful snapshot equal to the host RP; false is an I/O failure. */
	bool (*producer)(void *, enum hes_wcn_ring_id, uint64_t *);
	uint64_t (*now_ms)(void *);
	void (*sleep_ms)(void *, unsigned);
};

struct hes_wcn_transport {
	struct hes_wcn_runtime *rt;
	struct hes_wcn_dma_layout layout;
	struct hes_wcn_transport_io io;
	struct hes_wcn_qmi_config client;
	uint8_t *arena;
	size_t rx_bytes;
	bool failed, rx_ready, opened, hello_replied;
	uint8_t ind_queue[HES_WCN_IND_QUEUE][HES_WCN_IND_MAX];
	uint16_t ind_len[HES_WCN_IND_QUEUE];
	uint8_t ind_read, ind_write, ind_count;
};
/* No allocation or MMIO. rt must be freshly initialized by fw_init() with
 * its qmi member still fresh (no live grants/pending handshake); init refuses
 * to overwrite a runtime carrying QMI ownership. Writes only context, ring and
 * payload regions; retains images/vectors.
 * The owner must publish these contexts during READY, reserve the two MSI
 * vectors, and hold M0 and DMA mappings throughout polling. */
bool hes_wcn_transport_init(struct hes_wcn_transport *, struct hes_wcn_runtime *,
                            const struct hes_wcn_dma_layout *, uint8_t *arena,
                            size_t cap, const struct hes_wcn_transport_io *);
/* After the owner's bounded BHI/READY/M0 launch, observe mission-mode EE,
 * start TX20/RX21, post RX and exchange HELLO for WLFW announcements.
 * Returns the actual matching NEW_SERVER length in the RX region.
 * Exchange returns only the outstanding QMI response. Supported zero-txn
 * indications that arrive before a reply are preserved in a bounded queue
 * (overflow fails closed) and returned later by hes_wcn_transport_receive();
 * they are never applied before the barrier reply. Other traffic is drained,
 * and addressed confirm_rx data receives RESUME_TX. Single caller, one
 * datagram per direction. Any error/timeout poisons the transport and
 * requires the owner to quiesce DMA before releasing or reusing the arena. */
size_t hes_wcn_transport_open(struct hes_wcn_transport *, const struct hes_wcn_qmi_config *);
size_t hes_wcn_transport_exchange(struct hes_wcn_transport *, size_t tx_bytes);
/* Return one validated supported indication (queued early or newly received)
 * in the RX region, waiting at most HES_WCN_EXCHANGE_TIMEOUT_MS for new
 * traffic. Zero means timeout/error and poisons the transport. The caller
 * dispatches it through hes_wcn_qmi_indication() only while awaiting it. */
size_t hes_wcn_transport_receive(struct hes_wcn_transport *);

#ifdef __cplusplus
}
#endif
#endif
