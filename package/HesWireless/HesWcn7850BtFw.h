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

/* Validated NVM envelope metadata. Supported profiles are a direct type-2
 * file, or a type-4 outer envelope containing exactly one nested type-2 set
 * that fills the outer payload completely. Extra/unknown nested sets and
 * trailing bytes are rejected so the whole transmitted file stays validated.
 * Each critical tag (BD_ADDR/HCI/deep-sleep) may appear at most once.
 * The source is borrowed and never modified; the combined transaction writes
 * the WCN3991+ HCI baud byte into each transmitted segment of a writable wire
 * copy, and requires one expected BD_ADDR tag for final verification.
 *
 * Transport policy is awake-only: this port has no Linux qca IBS wake/sleep
 * or deep-sleep state machine. NVM files that already request in-band sleep
 * (HCI tag byte 0 bit 7) or deep sleep (deep-sleep tag byte 0 bit 0) are
 * rejected instead of enabling a wire power mode the owner cannot service. */
struct hes_wcn_bt_nvm {
	const uint8_t *file;
	size_t size, set_offset, set_size;
	bool has_bdaddr;
	uint8_t bdaddr[6];
};

bool hes_wcn_bt_tlv_parse(const uint8_t *src, size_t len, struct hes_wcn_bt_tlv *out);
bool hes_wcn_bt_patch_parse(const uint8_t *src, size_t len, struct hes_wcn_bt_tlv *out);
bool hes_wcn_bt_nvm_parse(const uint8_t *src, size_t len, struct hes_wcn_bt_nvm *out);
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

/* Required owner lifecycle around the one local rate change in the combined
 * WCN7850 setup. A ready inherited SE5 UART has S_ACTIVE RX set, while the
 * clock divider may only change with both active bits clear and FIFOs empty.
 * stop must disable issue, confirm empty FIFOs and make the UART inactive
 * without changing clocks. restart must restore the inherited UART
 * configuration at the new rate and confirm the ready active state. On a
 * failure after stop, setup issues no more commands; the owner must confirm
 * quiescence and recover. Unexpected RX bytes must never be discarded to
 * make a rate switch appear successful. */
struct hes_wcn_bt_uart_lifecycle {
	void *ctx;
	bool (*stop)(void *ctx);
	bool (*restart)(void *ctx);
};

enum hes_wcn_bt_setup_phase {
	HES_BT_SETUP_READY,
	HES_BT_SETUP_BAUD,
	HES_BT_SETUP_SWITCH,
	HES_BT_SETUP_PATCH,
	HES_BT_SETUP_PATCH_DELAY,
	HES_BT_SETUP_BOARD_ID,
	HES_BT_SETUP_NVM,
	HES_BT_SETUP_LOGGING,
	HES_BT_SETUP_RESET,
	HES_BT_SETUP_BUILD_INFO,
	HES_BT_SETUP_LOCAL_VERSION,
	HES_BT_SETUP_BDADDR,
	HES_BT_SETUP_DONE
};

struct hes_wcn_bt_setup {
	struct hes_wcn_bt_tlv patch;
	struct hes_wcn_bt_nvm nvm;
	enum hes_wcn_bt_setup_phase phase;
	uint8_t patch_mode;
	size_t patch_segments, nvm_segments;
	size_t patch_sent, nvm_sent;
	/* Internal streaming NVM baud-byte cursor. */
	size_t nvm_next_tag, nvm_tag_data, nvm_tag_end;
	uint16_t nvm_tag_id;
	bool nvm_tag_active;
	/* Per-session FIFO carry across H4 event waits; failed transactions
	 * leave this poisoned so no byte stream can be resynchronized. */
	struct hes_wcn_bt_rx rx;
	bool initialized, waiting, started, failed, done, bdaddr_match;
	uint16_t board_id;
};

/* Single-shot WCN7850 patch+NVM transaction. init validates both immutable
 * images and requires an expected NVM BD_ADDR tag. Patch download modes 0/2
 * wait for every segment; modes 1/3 send full intermediate segments without
 * waiting and always await the final (last/short) segment, matching btqca.c
 * wire behavior on WCN7850's Command Complete path. run requires the explicit
 * UART lifecycle and local rate hook, performs one baud switch, patch,
 * board-ID query, NVM, logging disable, reset, build-info, local-version and
 * BD_ADDR checks. A valid 0x1009 reply with a different address fails.
 * Event replies use the per-setup coalescing stream carry, and any failure
 * poisons the single-shot state including that carry. */
bool hes_wcn_bt_setup_init(struct hes_wcn_bt_setup *st,
                           const uint8_t *patch, size_t patch_len,
                           const uint8_t *nvm, size_t nvm_len);
bool hes_wcn_bt_setup_run(struct hes_wcn_bt_setup *st,
                          const struct hes_wcn_bt_io *io,
                          hes_wcn_bt_set_rate set_rate,
                          const struct hes_wcn_bt_uart_lifecycle *lifecycle);

#ifdef __cplusplus
}
#endif
#endif
