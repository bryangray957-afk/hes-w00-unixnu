/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#ifndef HES_WCN7850_QMI_H
#define HES_WCN7850_QMI_H

#include "HesWcn7850Proto.h"

#ifdef __cplusplus
extern "C" {
#endif

#define HES_WLFW_SERVICE         0x0045U
#define HES_WLFW_BDF_BYTES       6144U
#define HES_WLFW_CLIENT_ID       UINT32_C(0x4b4e454c)
#define HES_WLFW_MAX_MEM_SEGS    52U
#define HES_WLFW_MAX_MEM_CFG     2U
#define HES_WLFW_MEM_ALIGN       4096U
#define HES_QMI_HEADER_BYTES     7U
#define HES_QMI_REQUEST          0U
#define HES_QMI_RESPONSE         2U
#define HES_QMI_INDICATION       4U
#define HES_WLFW_ERROR_LOCAL     0xffffU

enum hes_wcn_wlfw {
	HES_WLFW_UNINIT = 0,
	HES_WLFW_IND_REGISTER = 0x20,
	HES_WLFW_WLAN_MODE = 0x22,
	HES_WLFW_WLAN_CFG = 0x23,
	HES_WLFW_CAP = 0x24,
	HES_WLFW_BDF_DOWNLOAD = 0x25,
	HES_WLFW_WLAN_INI = 0x2f,
	HES_WLFW_HOST_CAP = 0x34,
	HES_WLFW_REQUEST_MEM = 0x35,
	HES_WLFW_RESPOND_MEM = 0x36,
	HES_WLFW_FW_MEM_READY = 0x37,
	HES_WLFW_FW_READY = 0x38,
	HES_WLFW_M3_INFO = 0x3c,
	HES_WLFW_DONE = 0x100,
	HES_WLFW_FAILED = 0x101,
	/* Internal wait phases. No request is emitted while in these phases. */
	HES_WLFW_WAIT_REQUEST_MEM = 0x102,
	HES_WLFW_WAIT_FW_MEM_READY = 0x103,
	HES_WLFW_WAIT_FW_READY = 0x104
};

/* Memory region types from the WLANFW QMI service. Only regions that host
 * firmware RAM is allowed to use are accepted from a grant. BDF is downloaded
 * through the BDF request, so BDF/static-device region types are not grants. */
enum hes_wcn_wlfw_mem_type {
	HES_WLFW_MEM_HOST_DDR = 1,
	HES_WLFW_MEM_M3_DUMP = 3,
	HES_WLFW_MEM_CALDB = 4,
	HES_WLFW_MEM_PAGEABLE = 9
};

/* Same buffer rules as Proto. Decoded views borrow the original bytes.
 * TLV decode consumes one field. Message decode requires one QRTR datagram.
 * A decoded REQUEST_MEM keeps only a borrowed view of its segment TLV; use
 * hes_wcn_qmi_mem_begin/next to walk one bounded segment at a time. */
struct hes_wcn_qmi_tlv {
	uint8_t tag;
	const uint8_t *value;
	size_t len;
};

struct hes_wcn_qmi_mem_cfg {
	uint64_t offset;
	uint32_t size;
	uint8_t secure;
};

struct hes_wcn_qmi_mem_req {
	uint32_t size;
	int32_t type;
	uint8_t cfg_count;
	struct hes_wcn_qmi_mem_cfg cfg[HES_WLFW_MAX_MEM_CFG];
};

struct hes_wcn_qmi_mem_iter {
	const uint8_t *at;
	size_t left;
	uint8_t count, index;
};

/* A host-owned DMA reservation supplied by the caller, never by firmware.
 * dma is the mapped device-visible address (4K aligned, inside the host DMA
 * aperture). size is the number of mapped bytes reserved and must cover the
 * requested segment size. type must match the request type exactly. */
struct hes_wcn_qmi_mem_grant {
	uint64_t dma;
	uint64_t size;
	int32_t type;
};

/* Explicit memory owner. grant() is called once per supported segment of a
 * validated REQUEST_MEM indication. It must fail closed rather than fabricate
 * memory or reuse firmware-provided addresses. If grant() returns true, the
 * returned reservation belongs to the QMI state until retired, even when its
 * geometry is later rejected. release() is optional and is invoked only by
 * hes_wcn_qmi_retire_memory(..., true) after the caller has confirmed device
 * DMA is quiesced; errors and timeouts never release memory. The owner object
 * and any memory it hands over must outlive the QMI state and the arena. */
struct hes_wcn_qmi_mem_owner {
	void *ctx;
	bool (*grant)(void *ctx, const struct hes_wcn_qmi_mem_req *req,
	              struct hes_wcn_qmi_mem_grant *out);
	void (*release)(void *ctx, const struct hes_wcn_qmi_mem_grant *grant);
};

/* Small decoded message metadata only. No segment array is embedded. */
struct hes_wcn_qmi_msg {
	struct hes_wcn_qrtr packet;
	uint16_t txn, id, result, error;
	uint8_t type;
	const uint8_t *tlvs;
	size_t len;
	bool has_board;
	uint32_t board_id;
	const uint8_t *mem;
	size_t mem_len;
	uint8_t mem_count;
};

size_t hes_wcn_qmi_tlv_encode(uint8_t *dst, size_t cap, const struct hes_wcn_qmi_tlv *field);
size_t hes_wcn_qmi_tlv_decode(const uint8_t *src, size_t len, struct hes_wcn_qmi_tlv *out);
bool hes_wcn_qmi_decode(const uint8_t *src, size_t len, struct hes_wcn_qmi_msg *out);
bool hes_wcn_qmi_indication_id(uint16_t id);
bool hes_wcn_qmi_mem_type_supported(int32_t type);
/* Iterate a fully validated REQUEST_MEM indication one borrowed segment at a
 * time. A segment record is ~48 bytes, never the whole 52-segment list. */
bool hes_wcn_qmi_mem_begin(const struct hes_wcn_qmi_msg *msg,
                           struct hes_wcn_qmi_mem_iter *it);
bool hes_wcn_qmi_mem_next(struct hes_wcn_qmi_mem_iter *it,
                          struct hes_wcn_qmi_mem_req *out);

struct hes_wcn_qmi_config {
	uint32_t node, port, instance; /* local client and desired WLFW instance */
	const uint8_t *bdf;           /* pinned until the last segment is acknowledged */
	size_t bdf_size;
	uint32_t file_id;
	uint64_t m3_dma;
	size_t m3_size;
	/* Optional explicit memory owner for REQUEST_MEM regions. Null fails
	 * closed when firmware asks for host memory; no allocation is fabricated. */
	const struct hes_wcn_qmi_mem_owner *mem_owner;
};

/* Lifecycle contract: callers must zero-initialize this object (static storage,
 * = {0}, or memset) before the first hes_wcn_qmi_init(), and must not reuse it
 * after init until hes_wcn_qmi_retire_memory(..., true) has released all
 * grants and returned it to the fresh UNINIT/zero state. init rejects any
 * active handshake, pending RPC, retained grant or non-UNINIT state instead of
 * overwriting ownership. This avoids inspecting uninitialized C objects. */
struct hes_wcn_qmi {
	struct hes_wcn_qmi_config config;
	uint32_t peer_node, peer_port;
	enum hes_wcn_wlfw phase;
	uint16_t txn, error;
	bool waiting, has_board;
	uint32_t board_id;
	size_t acknowledged;
	bool mem_requested, mem_acknowledged, fw_mem_ready, fw_ready;
	uint8_t mem_count;
	struct hes_wcn_qmi_mem_grant mem[HES_WLFW_MAX_MEM_SEGS];
	uint32_t mem_size[HES_WLFW_MAX_MEM_SEGS];
};

/* True only for a zero/UNINIT object with no configuration, peer, pending RPC,
 * board/readiness state or retained grants. Caller supplies a zeroed or
 * successfully retired object per the lifecycle contract above. */
bool hes_wcn_qmi_fresh(const struct hes_wcn_qmi *q);

/* Resolve the service using QRTR NEW_SERVER. Service IDs are not data ports.
 * One in-flight request. A well-formed negative reply is consumed and moves
 * to FAILED. Invalid or unrelated traffic never advances the transaction. */
bool hes_wcn_qmi_server(const struct hes_wcn_qmi_config *config,
                        const uint8_t *server, size_t len);
/* One-shot initializer for a fresh/zeroed object. Fails without modifying q
 * if q is live, has retained grants, is mid-RPC/readiness, or has stale
 * ownership state. After retire(..., true) the zeroed object may be freshly
 * initialized again. */
bool hes_wcn_qmi_init(struct hes_wcn_qmi *q, const struct hes_wcn_qmi_config *config,
                      const uint8_t *server, size_t len, uint16_t first_txn);
size_t hes_wcn_qmi_request(struct hes_wcn_qmi *q, uint8_t *dst, size_t cap);
bool hes_wcn_qmi_response(struct hes_wcn_qmi *q, const uint8_t *src, size_t len);

/* Asynchronous indications use zero transaction IDs and the peer service
 * address. Supported REQUEST_MEM, FW_MEM_READY and FW_READY indications are
 * validated and applied in protocol order. Malformed, duplicate, wrong-peer
 * or out-of-order indications are rejected without advancing state. A failed
 * local memory grant marks FAILED and retains already acquired grants for
 * explicit quiesced cleanup. */
bool hes_wcn_qmi_indication(struct hes_wcn_qmi *q, const uint8_t *src, size_t len);
bool hes_wcn_qmi_can_request(const struct hes_wcn_qmi *q);
bool hes_wcn_qmi_awaiting_indication(const struct hes_wcn_qmi *q);

/* Call only after device DMA is quiesced (for example after owner shutdown
 * confirmed). false without dma_quiesced performs no release and leaves the
 * object unchanged. With true it releases every retained grant exactly once
 * and zeroes/invalidate the whole handshake (phase UNINIT, no txn/waiting/
 * readiness), so no successful request/response/indication is possible until
 * an intentional fresh hes_wcn_qmi_init(). Ambiguous errors and timeouts never
 * call owner.release or retire by themselves. */
bool hes_wcn_qmi_retire_memory(struct hes_wcn_qmi *q, bool dma_quiesced);

#ifdef __cplusplus
}
#endif
#endif
