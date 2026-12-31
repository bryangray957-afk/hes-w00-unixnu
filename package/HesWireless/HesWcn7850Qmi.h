/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#ifndef HES_WCN7850_QMI_H
#define HES_WCN7850_QMI_H

#include "HesWcn7850Proto.h"

#ifdef __cplusplus
extern "C" {
#endif

#define HES_WLFW_SERVICE         0x0045U
#define HES_WLFW_BDF_BYTES       6144U
#define HES_QMI_HEADER_BYTES     7U
#define HES_QMI_REQUEST          0U
#define HES_QMI_RESPONSE         2U

enum hes_wcn_wlfw {
	HES_WLFW_IND_REGISTER = 0x20,
	HES_WLFW_WLAN_MODE = 0x22,
	HES_WLFW_WLAN_CFG = 0x23,
	HES_WLFW_CAP = 0x24,
	HES_WLFW_BDF_DOWNLOAD = 0x25,
	HES_WLFW_M3_INFO = 0x3c,
	HES_WLFW_DONE = 0x100,
	HES_WLFW_FAILED
};

/* Same buffer rules as Proto. Decoded views borrow the original bytes.
 * TLV decode consumes one field. Message decode requires one QRTR datagram. */
struct hes_wcn_qmi_tlv {
	uint8_t tag;
	const uint8_t *value;
	size_t len;
};

struct hes_wcn_qmi_msg {
	struct hes_wcn_qrtr packet;
	uint16_t txn, id, result, error;
	uint8_t type;
	const uint8_t *tlvs;
	size_t len;
	bool has_board;
	uint32_t board_id;
};

size_t hes_wcn_qmi_tlv_encode(uint8_t *dst, size_t cap, const struct hes_wcn_qmi_tlv *field);
size_t hes_wcn_qmi_tlv_decode(const uint8_t *src, size_t len, struct hes_wcn_qmi_tlv *out);
bool hes_wcn_qmi_decode(const uint8_t *src, size_t len, struct hes_wcn_qmi_msg *out);

struct hes_wcn_qmi_config {
	uint32_t node, port, instance; /* local client and desired WLFW instance */
	const uint8_t *bdf;           /* pinned until the last segment is acknowledged */
	size_t bdf_size;
	uint32_t file_id;
	uint64_t m3_dma;
	size_t m3_size;
};

struct hes_wcn_qmi {
	struct hes_wcn_qmi_config config;
	uint32_t peer_node, peer_port;
	enum hes_wcn_wlfw phase;
	uint16_t txn, error;
	bool waiting, has_board;
	uint32_t board_id;
	size_t acknowledged;
};

/* Resolve the service using QRTR NEW_SERVER. Service IDs are not data ports.
 * One in-flight request. A well-formed negative reply is consumed and moves
 * to FAILED. Invalid or unrelated traffic never advances the transaction. */
bool hes_wcn_qmi_init(struct hes_wcn_qmi *q, const struct hes_wcn_qmi_config *config,
                      const uint8_t *server, size_t len, uint16_t first_txn);
size_t hes_wcn_qmi_request(struct hes_wcn_qmi *q, uint8_t *dst, size_t cap);
bool hes_wcn_qmi_response(struct hes_wcn_qmi *q, const uint8_t *src, size_t len);

#ifdef __cplusplus
}
#endif
#endif
