/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#include "HesWcn7850BtFw.h"
#include "HesWcn7850Proto.h"
#include "HesWcn7850Wire.h"

#include <string.h>

enum {
	EDL_OPCODE = 0xfc00, EDL_TLV = 0x1e, BAUD_OPCODE = 0xfc48,
	RESET_OPCODE = 0x0c03, READ_LOCAL_VERSION_OPCODE = 0x1001,
	READ_BDADDR_OPCODE = 0x1009,
	DISABLE_LOGGING_OPCODE = 0xfc17, DISABLE_LOGGING_SUBOP = 0x14,
	GET_BUILD_INFO_CMD = 0x20, GET_BID_CMD = 0x23,
	EDL_CMD_REQ_RES = 0x00, EDL_BID_RES = 0x23, EDL_BUILD_RES = 0x20,
	HCI_EV_CMD_COMPLETE = 0x0e, HCI_EV_CMD_STATUS = 0x0f,
	NVM_TAG_BD_ADDR = 2, NVM_TAG_HCI = 17, NVM_TAG_DEEP_SLEEP = 27,
	NVM_BAUD_RATE = 0x0e, SETUP_MAX_IGNORED_EVENTS = 8
};

bool
hes_wcn_bt_tlv_parse(const uint8_t *src, size_t len, struct hes_wcn_bt_tlv *out)
{
	if (!src || !out || len <= 4 || len - 4 > 0xffffffU || get32(src) >> 8 != len - 4)
		return false;
	size_t payload = len - 4;
	if (src[0] == HES_BT_PATCH) {
		if (payload <= 24)
			return false;
		uint32_t total = get32(src + 4), data = get32(src + 8);
		/* The patch can carry a signature after the executable bytes. */
		if (!data || data > payload - 24 || data > total || total > payload)
			return false;
	} else if (src[0] == HES_BT_NVM) {
		/* A tag has a 16-bit ID and length followed by eight reserved bytes. */
		for (size_t at = 4; at < len;) {
			if (len - at < 12)
				return false;
			size_t n = get16(src + at + 2);
			if (!n || n > len - at - 12)
				return false;
			at += 12 + n;
		}
	} else {
		return false;
	}
	*out = (struct hes_wcn_bt_tlv){
		src, len, payload, 1 + (len - 1) / HES_BT_EDL_BYTES, src[0]
	};
	return true;
}

bool
hes_wcn_bt_patch_parse(const uint8_t *src, size_t len, struct hes_wcn_bt_tlv *out)
{
	struct hes_wcn_bt_tlv t;
	if (!hes_wcn_bt_tlv_parse(src, len, &t) || t.type != HES_BT_PATCH || len <= 14)
		return false;
	/* tlv_type_patch.download_mode is at file offset 14:
	 * 0 NONE (wait every CC), 1 VSE, 2 CC, 3 VSE+CC. btqca.c sends full
	 * intermediate segments of modes 1/3 with __hci_cmd_send (no wait) and
	 * always waits for the final, last-or-short segment. Its synthetic
	 * Command Complete is only Linux host HCI command-accounting, not a
	 * controller wire requirement. Unknown modes are rejected. */
	if (src[14] > 3)
		return false;
	*out = t;
	return true;
}

bool
hes_wcn_bt_nvm_parse(const uint8_t *src, size_t len, struct hes_wcn_bt_nvm *out)
{
	if (!src || !out || len <= 4 || len - 4 > 0xffffffU ||
	    (get32(src) >> 8) != len - 4)
		return false;
	size_t set_offset, set_size;
	if (src[0] == HES_BT_NVM) {
		set_offset = 4;
		set_size = len - 4;
	} else if (src[0] == 4) {
		/* Supported outer profile: exactly one nested type-2 set that
		 * fills the whole outer payload. Additional/unknown nested sets
		 * could alter UART/sleep behavior and this awake-only transport
		 * cannot validate them, so reject that profile rather than
		 * transmitting unvalidated set data. */
		if (len < 8 || (get32(src + 4) & 0xffU) != HES_BT_NVM)
			return false;
		set_offset = 8;
		set_size = get32(src + 4) >> 8;
		if (!set_size || set_size != len - 8)
			return false;
	} else {
		return false;
	}
	if (set_size < 12)
		return false;
	struct hes_wcn_bt_nvm result = {
		src, len, set_offset, set_size, false, {0}
	};
	/* Critical tags must be unique; last-tag-wins would make the wire
	 * power/address policy depend on tag order. */
	bool seen_bdaddr = false, seen_hci = false, seen_deep_sleep = false;
	size_t end = set_offset + set_size;
	size_t at = set_offset;
	while (at < end) {
		if (end - at < 12)
			return false;
		uint16_t id = get16(src + at), tag_len = get16(src + at + 2);
		if (!tag_len || tag_len > end - at - 12)
			return false;
		const uint8_t *data = src + at + 12;
		switch (id) {
		case NVM_TAG_BD_ADDR:
			if (tag_len != 6 || seen_bdaddr)
				return false;
			seen_bdaddr = true;
			memcpy(result.bdaddr, data, 6);
			result.has_bdaddr = true;
			break;
		case NVM_TAG_HCI:
			if (tag_len < 3 || seen_hci)
				return false;
			seen_hci = true;
			/* Linux ORs 0x80 into byte 0 to enable in-band sleep.
			 * This port has no IBS wake/sleep transport: reject a
			 * file that already enables it and never set it below. */
			if (data[0] & 0x80)
				return false;
			break;
		case NVM_TAG_DEEP_SLEEP:
			if (tag_len < 1 || seen_deep_sleep)
				return false;
			seen_deep_sleep = true;
			/* Linux ORs 0x01 into byte 0 for deep sleep. No such
			 * controller power state is serviced here; fail closed. */
			if (data[0] & 0x01)
				return false;
			break;
		default:
			break;
		}
		at += 12 + tag_len;
	}
	*out = result;
	return true;
}

size_t
hes_wcn_bt_edl(uint8_t *dst, size_t cap, const struct hes_wcn_bt_tlv *t,
               size_t index, struct hes_wcn_bt_segment *out)
{
	if (!dst || !t || !out || !t->file || t->size <= 4 || t->size - 4 > 0xffffffU ||
	    t->payload_size != t->size - 4 || t->type != t->file[0] ||
	    (t->type != HES_BT_PATCH && t->type != HES_BT_NVM) ||
	    (get32(t->file) >> 8) != t->payload_size ||
	    t->segments != 1 + (t->size - 1) / HES_BT_EDL_BYTES || index >= t->segments)
		return 0;
	size_t offset = index * HES_BT_EDL_BYTES;
	size_t n = t->size - offset;
	if (n > HES_BT_EDL_BYTES)
		n = HES_BT_EDL_BYTES;
	/* The controller needs the TLV envelope too. Progress is host metadata,
	 * never inserted between the count and the firmware bytes. */
	uint8_t payload[2 + HES_BT_EDL_BYTES] = { EDL_TLV, (uint8_t)n };
	for (size_t i = 0; i < n; ++i)
		payload[2 + i] = t->file[offset + i];
	const struct hes_wcn_h4 cmd = { HES_H4_CMD, EDL_OPCODE, payload, n + 2 };
	size_t bytes = hes_wcn_h4_encode(dst, cap, &cmd);
	if (bytes)
		*out = (struct hes_wcn_bt_segment){ index, t->segments, n, t->segments - index - 1 };
	return bytes;
}

size_t
hes_wcn_bt_baud(uint8_t *dst, size_t cap, uint32_t from, uint32_t to)
{
	const uint8_t code = 0x0e;
	const struct hes_wcn_h4 cmd = { HES_H4_CMD, BAUD_OPCODE, &code, 1 };
	if (from != HES_BT_BAUD_INITIAL || to != HES_BT_BAUD_DOWNLOAD)
		return 0;
	return hes_wcn_h4_encode(dst, cap, &cmd);
}

bool
hes_wcn_bt_fw_init(struct hes_wcn_bt_fw *fw, const uint8_t *src, size_t len)
{
	struct hes_wcn_bt_fw tmp = { .phase = HES_BT_BAUD };
	if (!fw || !hes_wcn_bt_tlv_parse(src, len, &tmp.image))
		return false;
	*fw = tmp;
	return true;
}

size_t
hes_wcn_bt_fw_next(struct hes_wcn_bt_fw *fw, uint8_t *dst, size_t cap)
{
	if (!fw || fw->waiting || !fw->image.file)
		return 0;
	size_t n;
	struct hes_wcn_bt_segment segment;
	switch (fw->phase) {
	case HES_BT_BAUD:
		n = hes_wcn_bt_baud(dst, cap, HES_BT_BAUD_INITIAL, HES_BT_BAUD_DOWNLOAD);
		break;
	case HES_BT_EDL:
		n = hes_wcn_bt_edl(dst, cap, &fw->image, fw->next, &segment);
		break;
	case HES_BT_RESET: n = hes_wcn_h4_reset(dst, cap); break;
	case HES_BT_VERSION: n = hes_wcn_h4_read_version(dst, cap); break;
	default: return 0;
	}
	if (n)
		fw->waiting = true;
	return n;
}

bool
hes_wcn_bt_fw_ack(struct hes_wcn_bt_fw *fw, const uint8_t *event, size_t len)
{
	struct hes_wcn_h4 e;
	if (!fw || !fw->waiting || !len || hes_wcn_h4_decode(event, len, &e) != len ||
	    e.type != HES_H4_EVT)
		return false;
	const uint8_t *p = e.payload;
	bool complete = e.field == 0x0e && e.len >= 4 && p[0] && !p[3];
	switch (fw->phase) {
	case HES_BT_BAUD:
		if (!(complete && e.len == 4 && get16(p + 1) == BAUD_OPCODE) &&
		    !(e.field == 0xff && e.len == 2 && p[0] == 0x92 && p[1] == 1))
			return false;
		fw->phase = HES_BT_EDL;
		break;
	case HES_BT_EDL:
		if (fw->next >= fw->image.segments ||
		    !((complete && get16(p + 1) == EDL_OPCODE &&
		       (e.len == 4 || (e.len == 5 && p[4] == EDL_TLV))) ||
		      (e.field == 0xff && e.len == 3 && !p[0] && p[1] == 4 && !p[2])))
			return false;
		if (++fw->next == fw->image.segments)
			fw->phase = HES_BT_RESET;
		break;
	case HES_BT_RESET:
		if (!complete || e.len != 4 || get16(p + 1) != 0x0c03)
			return false;
		fw->phase = HES_BT_VERSION;
		break;
	case HES_BT_VERSION:
		if (!complete || e.len != 12 || get16(p + 1) != 0x1001)
			return false;
		fw->phase = HES_BT_DONE;
		break;
	default: return false;
	}
	fw->waiting = false;
	return true;
}

bool
hes_wcn_bt_download(struct hes_wcn_bt_fw *fw, const struct hes_wcn_bt_io *io,
                    hes_wcn_bt_set_rate set_rate)
{
	struct hes_wcn_bt_census c;
	if (!fw || fw->phase != HES_BT_BAUD || fw->waiting || !fw->image.file ||
	    !set_rate || !io || !io->write || !io->sleep_ms ||
	    !hes_wcn_bt_census_read(io, &c) || !c.ready || !set_rate(io, HES_BT_BAUD_INITIAL))
		return false;
	while (fw->phase != HES_BT_DONE) {
		uint8_t cmd[6 + HES_BT_EDL_BYTES], event[3 + UINT8_MAX];
		size_t n = hes_wcn_bt_fw_next(fw, cmd, sizeof(cmd));
		if (!n || !hes_wcn_bt_uart_send(io, cmd, n))
			return false;
		if (fw->phase == HES_BT_BAUD && !set_rate(io, HES_BT_BAUD_DOWNLOAD))
			return false;
		n = hes_wcn_bt_uart_event(io, event, sizeof(event));
		if (!hes_wcn_bt_fw_ack(fw, event, n))
			return false;
	}
	return true;
}

static bool
setup_fail(struct hes_wcn_bt_setup *st)
{
	st->failed = true;
	st->waiting = false;
	st->rx.poisoned = true;
	return false;
}

static void
setup_nvm_apply(struct hes_wcn_bt_setup *st, size_t seg_off, uint8_t *payload)
{
	size_t seg_end = seg_off + payload[1];
	size_t set_end = st->nvm.set_offset + st->nvm.set_size;
	while (st->nvm_tag_active ||
	       (st->nvm_next_tag < seg_end && st->nvm_next_tag < set_end)) {
		if (!st->nvm_tag_active) {
			size_t at = st->nvm_next_tag;
			if (at >= seg_end || at >= set_end)
				break;
			st->nvm_tag_id = get16(st->nvm.file + at);
			size_t tag_len = get16(st->nvm.file + at + 2);
			st->nvm_tag_data = at + 12;
			st->nvm_tag_end = st->nvm_tag_data + tag_len;
			st->nvm_tag_active = true;
		}
		size_t d = st->nvm_tag_data;
		if (st->nvm_tag_id == NVM_TAG_HCI) {
			/* Source WCN3991+ sets the UART baud byte (data[1]).
			 * Sleep-enable bit 0x80 is deliberately not set: this
			 * transport is awake-only and nvm_parse rejected files
			 * with that bit already present. */
			if (d + 1 >= seg_off && d + 1 < seg_end)
				payload[2 + d + 1 - seg_off] = NVM_BAUD_RATE;
		}
		if (st->nvm_tag_end <= seg_end) {
			st->nvm_next_tag = st->nvm_tag_end;
			st->nvm_tag_active = false;
		} else {
			break;
		}
	}
}

static size_t
setup_segment(struct hes_wcn_bt_setup *st, bool nvm, size_t index,
              uint8_t *dst, size_t cap)
{
	const uint8_t *file = nvm ? st->nvm.file : st->patch.file;
	size_t size = nvm ? st->nvm.size : st->patch.size;
	size_t count = nvm ? st->nvm_segments : st->patch_segments;
	if (!dst || !file || index >= count)
		return 0;
	size_t offset = index * HES_BT_EDL_BYTES;
	if (offset >= size)
		return 0;
	size_t n = size - offset;
	if (n > HES_BT_EDL_BYTES)
		n = HES_BT_EDL_BYTES;
	uint8_t payload[2 + HES_BT_EDL_BYTES] = { EDL_TLV, (uint8_t)n };
	for (size_t i = 0; i < n; ++i)
		payload[2 + i] = file[offset + i];
	if (nvm)
		setup_nvm_apply(st, offset, payload);
	const struct hes_wcn_h4 cmd = { HES_H4_CMD, EDL_OPCODE, payload, n + 2 };
	return hes_wcn_h4_encode(dst, cap, &cmd);
}

enum setup_expected {
	SETUP_EXPECT_SEGMENT,
	SETUP_EXPECT_BOARD_ID,
	SETUP_EXPECT_LOGGING,
	SETUP_EXPECT_RESET,
	SETUP_EXPECT_BUILD_INFO,
	SETUP_EXPECT_LOCAL_VERSION,
	SETUP_EXPECT_BDADDR
};

enum setup_response {
	SETUP_RESPONSE_IGNORE,
	SETUP_RESPONSE_OK,
	SETUP_RESPONSE_FAIL
};

static enum setup_response
setup_check_response(struct hes_wcn_bt_setup *st, const uint8_t *event,
                     size_t len, uint16_t opcode, enum setup_expected expected)
{
	struct hes_wcn_h4 ev;
	if (hes_wcn_h4_decode(event, len, &ev) != len || ev.type != HES_H4_EVT)
		return SETUP_RESPONSE_FAIL;
	/* Command Status with an error for the awaited command fails now;
	 * a success status only acknowledges receipt and still waits for CC. */
	if (ev.field == HCI_EV_CMD_STATUS) {
		if (ev.len != 4 || !ev.payload[1])
			return SETUP_RESPONSE_FAIL;
		if (get16(ev.payload + 2) != opcode)
			return SETUP_RESPONSE_IGNORE;
		return ev.payload[0] ? SETUP_RESPONSE_FAIL : SETUP_RESPONSE_IGNORE;
	}
	if (ev.field != HCI_EV_CMD_COMPLETE)
		return SETUP_RESPONSE_IGNORE;
	const uint8_t *p = ev.payload;
	size_t n = ev.len;
	if (n < 3 || !p[0])
		return SETUP_RESPONSE_FAIL;
	if (get16(p + 1) != opcode)
		return SETUP_RESPONSE_IGNORE;
	const uint8_t *q = p + 3;
	size_t m = n - 3;
	if (!m || q[0] != EDL_CMD_REQ_RES)
		return SETUP_RESPONSE_FAIL;
	switch (expected) {
	case SETUP_EXPECT_SEGMENT:
		if (m != 2 || q[1] != EDL_TLV)
			return SETUP_RESPONSE_FAIL;
		break;
	case SETUP_EXPECT_BOARD_ID:
		/* btqca.c: cresp=0, rtype=0x23, at least 3 data bytes;
		 * board id is data[1]<<8 | data[2]. */
		if (m < 5 || q[1] != EDL_BID_RES)
			return SETUP_RESPONSE_FAIL;
		st->board_id = (uint16_t)(((uint16_t)q[3] << 8) | q[4]);
		break;
	case SETUP_EXPECT_LOGGING:
		if (m != 1)
			return SETUP_RESPONSE_FAIL;
		break;
	case SETUP_EXPECT_RESET:
		if (m != 1)
			return SETUP_RESPONSE_FAIL;
		break;
	case SETUP_EXPECT_BUILD_INFO:
		if (m < 3 || q[1] != EDL_BUILD_RES || m != 3 + (size_t)q[2])
			return SETUP_RESPONSE_FAIL;
		break;
	case SETUP_EXPECT_LOCAL_VERSION:
		/* HCI_OP_READ_LOCAL_VERSION 0x1001: status + 8-byte
		 * hci_rp_read_local_version, exact total 9 bytes. */
		if (m != 9)
			return SETUP_RESPONSE_FAIL;
		break;
	case SETUP_EXPECT_BDADDR:
		/* HCI_OP_READ_BD_ADDR 0x1009: status + 6-byte address.
		 * Supported setup requires exactly one expected NVM address;
		 * a mismatching controller reply fails the transaction. */
		if (m != 7 || !st->nvm.has_bdaddr)
			return SETUP_RESPONSE_FAIL;
		if (memcmp(q + 1, st->nvm.bdaddr, 6)) {
			st->bdaddr_match = false;
			return SETUP_RESPONSE_FAIL;
		}
		st->bdaddr_match = true;
		break;
	default:
		return SETUP_RESPONSE_FAIL;
	}
	return SETUP_RESPONSE_OK;
}

static bool
setup_wait(struct hes_wcn_bt_setup *st, const struct hes_wcn_bt_io *io,
           uint16_t opcode, enum setup_expected expected)
{
	uint8_t event[3 + UINT8_MAX];
	unsigned ignored = 0;
	for (;;) {
		size_t n = hes_wcn_bt_uart_event_stream(io, &st->rx, event,
		                                        sizeof(event));
		if (!n)
			return false;
		enum setup_response r =
			setup_check_response(st, event, n, opcode, expected);
		if (r == SETUP_RESPONSE_OK)
			return true;
		if (r == SETUP_RESPONSE_FAIL || ++ignored >= SETUP_MAX_IGNORED_EVENTS)
			return false;
	}
}

static bool
setup_await(struct hes_wcn_bt_setup *st, const struct hes_wcn_bt_io *io,
            uint16_t opcode, enum setup_expected expected)
{
	st->waiting = true;
	if (!setup_wait(st, io, opcode, expected))
		return false;
	st->waiting = false;
	return true;
}

static bool
setup_exchange(struct hes_wcn_bt_setup *st, const struct hes_wcn_bt_io *io,
               const uint8_t *cmd, size_t len, uint16_t opcode,
               enum setup_expected expected)
{
	if (!len || !hes_wcn_bt_uart_send(io, cmd, len))
		return false;
	return setup_await(st, io, opcode, expected);
}

static bool
setup_vendor_command(struct hes_wcn_bt_setup *st, const struct hes_wcn_bt_io *io,
                     uint16_t opcode, const uint8_t *payload, size_t plen,
                     enum setup_expected expected)
{
	uint8_t cmd[4 + UINT8_MAX];
	const struct hes_wcn_h4 frame = { HES_H4_CMD, opcode, payload, plen };
	size_t n = hes_wcn_h4_encode(cmd, sizeof(cmd), &frame);
	return setup_exchange(st, io, cmd, n, opcode, expected);
}

static bool
setup_patch_skip_events(const struct hes_wcn_bt_setup *st, size_t index)
{
	/* btqca.c uses __hci_cmd_send without waiting only for modes VSE(1)
	 * and VSE+CC(3) on full intermediate segments. The last segment, and
	 * any short segment, is always changed to NONE and awaited. */
	if (st->patch_mode != 1 && st->patch_mode != 3)
		return false;
	size_t offset = index * HES_BT_EDL_BYTES;
	if (offset >= st->patch.size || index + 1 >= st->patch_segments)
		return false;
	return st->patch.size - offset >= HES_BT_EDL_BYTES;
}

static size_t
setup_read_bdaddr(uint8_t *dst, size_t cap)
{
	const struct hes_wcn_h4 cmd = { HES_H4_CMD, READ_BDADDR_OPCODE, NULL, 0 };
	return hes_wcn_h4_encode(dst, cap, &cmd);
}

bool
hes_wcn_bt_setup_init(struct hes_wcn_bt_setup *st,
                      const uint8_t *patch, size_t patch_len,
                      const uint8_t *nvm, size_t nvm_len)
{
	if (!st)
		return false;
	struct hes_wcn_bt_setup tmp = {0};
	if (!hes_wcn_bt_patch_parse(patch, patch_len, &tmp.patch) ||
	    !hes_wcn_bt_nvm_parse(nvm, nvm_len, &tmp.nvm) ||
	    !tmp.nvm.has_bdaddr)
		return false;
	tmp.patch_mode = tmp.patch.file[14];
	tmp.patch_segments = tmp.patch.segments;
	tmp.nvm_segments = 1 + (tmp.nvm.size - 1) / HES_BT_EDL_BYTES;
	tmp.nvm_next_tag = tmp.nvm.set_offset;
	tmp.phase = HES_BT_SETUP_READY;
	hes_wcn_bt_rx_init(&tmp.rx);
	tmp.initialized = true;
	*st = tmp;
	return true;
}

bool
hes_wcn_bt_setup_run(struct hes_wcn_bt_setup *st,
                     const struct hes_wcn_bt_io *io,
                     hes_wcn_bt_set_rate set_rate,
                     const struct hes_wcn_bt_uart_lifecycle *lifecycle)
{
	if (!st || st->started || st->done || st->failed || !st->initialized ||
	    st->phase != HES_BT_SETUP_READY)
		return false;
	st->started = true;
	if (!io || !io->read || !io->write || !io->sleep_ms || !set_rate ||
	    !lifecycle || !lifecycle->stop || !lifecycle->restart)
		return setup_fail(st);

	uint8_t cmd[4 + 2 + HES_BT_EDL_BYTES];
	struct hes_wcn_bt_census census;
	if (!hes_wcn_bt_census_read(io, &census) || !census.ready)
		return setup_fail(st);

	st->phase = HES_BT_SETUP_BAUD;
	size_t n = hes_wcn_bt_baud(cmd, sizeof(cmd), HES_BT_BAUD_INITIAL,
	                           HES_BT_BAUD_DOWNLOAD);
	if (!n || !hes_wcn_bt_uart_send(io, cmd, n))
		return setup_fail(st);
	/* qca_set_baudrate waits for TX drain, then 1-10 ms for WCN7850. */
	io->sleep_ms(io->ctx, 10);

	st->phase = HES_BT_SETUP_SWITCH;
	if (!lifecycle->stop(lifecycle->ctx))
		return setup_fail(st);
	if (!set_rate(io, HES_BT_BAUD_DOWNLOAD))
		return setup_fail(st);
	if (!lifecycle->restart(lifecycle->ctx))
		return setup_fail(st);
	if (!hes_wcn_bt_census_read(io, &census) || !census.ready)
		return setup_fail(st);

	st->phase = HES_BT_SETUP_PATCH;
	for (size_t i = 0; i < st->patch_segments; ++i) {
		n = setup_segment(st, false, i, cmd, sizeof(cmd));
		if (!n || !hes_wcn_bt_uart_send(io, cmd, n))
			return setup_fail(st);
		st->patch_sent = i + 1;
		if (!setup_patch_skip_events(st, i) &&
		    !setup_await(st, io, EDL_OPCODE, SETUP_EXPECT_SEGMENT))
			return setup_fail(st);
	}

	st->phase = HES_BT_SETUP_PATCH_DELAY;
	io->sleep_ms(io->ctx, 10);

	st->phase = HES_BT_SETUP_BOARD_ID;
	const uint8_t bid_cmd = GET_BID_CMD;
	if (!setup_vendor_command(st, io, EDL_OPCODE, &bid_cmd, 1,
	                          SETUP_EXPECT_BOARD_ID))
		return setup_fail(st);

	st->phase = HES_BT_SETUP_NVM;
	for (size_t i = 0; i < st->nvm_segments; ++i) {
		n = setup_segment(st, true, i, cmd, sizeof(cmd));
		if (!n || !hes_wcn_bt_uart_send(io, cmd, n))
			return setup_fail(st);
		st->nvm_sent = i + 1;
		if (!setup_await(st, io, EDL_OPCODE, SETUP_EXPECT_SEGMENT))
			return setup_fail(st);
	}
	if (st->nvm_tag_active ||
	    st->nvm_next_tag != st->nvm.set_offset + st->nvm.set_size)
		return setup_fail(st);

	st->phase = HES_BT_SETUP_LOGGING;
	const uint8_t logging_cmd[2] = { DISABLE_LOGGING_SUBOP, 0x00 };
	if (!setup_vendor_command(st, io, DISABLE_LOGGING_OPCODE, logging_cmd,
	                          sizeof(logging_cmd), SETUP_EXPECT_LOGGING))
		return setup_fail(st);

	st->phase = HES_BT_SETUP_RESET;
	n = hes_wcn_h4_reset(cmd, sizeof(cmd));
	if (!setup_exchange(st, io, cmd, n, RESET_OPCODE, SETUP_EXPECT_RESET))
		return setup_fail(st);

	st->phase = HES_BT_SETUP_BUILD_INFO;
	const uint8_t build_cmd = GET_BUILD_INFO_CMD;
	if (!setup_vendor_command(st, io, EDL_OPCODE, &build_cmd, 1,
	                          SETUP_EXPECT_BUILD_INFO))
		return setup_fail(st);

	st->phase = HES_BT_SETUP_LOCAL_VERSION;
	n = hes_wcn_h4_read_version(cmd, sizeof(cmd));
	if (!setup_exchange(st, io, cmd, n, READ_LOCAL_VERSION_OPCODE,
	                    SETUP_EXPECT_LOCAL_VERSION))
		return setup_fail(st);

	st->phase = HES_BT_SETUP_BDADDR;
	n = setup_read_bdaddr(cmd, sizeof(cmd));
	if (!setup_exchange(st, io, cmd, n, READ_BDADDR_OPCODE,
	                    SETUP_EXPECT_BDADDR))
		return setup_fail(st);

	st->phase = HES_BT_SETUP_DONE;
	st->done = true;
	return true;
}
