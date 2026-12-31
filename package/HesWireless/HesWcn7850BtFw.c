/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#include "HesWcn7850BtFw.h"
#include "HesWcn7850Proto.h"
#include "HesWcn7850Wire.h"

enum { EDL_OPCODE = 0xfc00, EDL_TLV = 0x1e, BAUD_OPCODE = 0xfc48 };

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
