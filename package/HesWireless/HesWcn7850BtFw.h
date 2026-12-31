/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#ifndef HES_WCN7850_BT_FW_H
#define HES_WCN7850_BT_FW_H

#include "HesWcn7850BtUart.h"

#ifdef __cplusplus
extern "C" {
#endif

#define HES_BT_PATCH            1U
#define HES_BT_NVM              2U
#define HES_BT_EDL_BYTES        243U /* 245 parameter bytes including selector and count */
#define HES_BT_BAUD_INITIAL     115200U
#define HES_BT_BAUD_DOWNLOAD    3000000U

struct hes_wcn_bt_tlv {
	const uint8_t *file; /* borrowed, including the four-byte envelope */
	size_t size, payload_size, segments;
	uint8_t type;
};

struct hes_wcn_bt_segment {
	size_t index, count, bytes, remaining; /* remaining segments after this one */
};

bool hes_wcn_bt_tlv_parse(const uint8_t *src, size_t len, struct hes_wcn_bt_tlv *out);
size_t hes_wcn_bt_edl(uint8_t *dst, size_t cap, const struct hes_wcn_bt_tlv *tlv,
                      size_t index, struct hes_wcn_bt_segment *out);
size_t hes_wcn_bt_baud(uint8_t *dst, size_t cap, uint32_t from, uint32_t to);

enum hes_wcn_bt_phase {
	HES_BT_BAUD, HES_BT_EDL, HES_BT_RESET, HES_BT_VERSION, HES_BT_DONE
};

struct hes_wcn_bt_fw {
	struct hes_wcn_bt_tlv image;
	enum hes_wcn_bt_phase phase;
	size_t next;
	bool waiting;
};

/* Stop-and-wait profile. On timeout or negative status discard the session.
 * No speculative advancement, including after the last EDL fragment. */
bool hes_wcn_bt_fw_init(struct hes_wcn_bt_fw *fw, const uint8_t *src, size_t len);
size_t hes_wcn_bt_fw_next(struct hes_wcn_bt_fw *fw, uint8_t *dst, size_t cap);
bool hes_wcn_bt_fw_ack(struct hes_wcn_bt_fw *fw, const uint8_t *event, size_t len);

/* The platform owns the clock parent and must confirm the local rate. */
typedef bool (*hes_wcn_bt_set_rate)(const struct hes_wcn_bt_io *, uint32_t baud);
bool hes_wcn_bt_download(struct hes_wcn_bt_fw *fw, const struct hes_wcn_bt_io *io,
                         hes_wcn_bt_set_rate set_rate);

#ifdef __cplusplus
}
#endif
#endif
