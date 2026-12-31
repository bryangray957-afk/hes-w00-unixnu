/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#include "HesWcn7850Qmi.h"
#include "HesWcn7850Wire.h"

size_t
hes_wcn_qmi_tlv_encode(uint8_t *dst, size_t cap, const struct hes_wcn_qmi_tlv *f)
{
	if (!dst || !f || !f->tag || !f->value || !f->len || f->len > UINT16_MAX - 3U ||
	    cap < 3 || f->len > cap - 3)
		return 0;
	dst[0] = f->tag;
	put16(dst + 1, (uint16_t)f->len);
	for (size_t i = 0; i < f->len; ++i)
		dst[3 + i] = f->value[i];
	return 3 + f->len;
}

size_t
hes_wcn_qmi_tlv_decode(const uint8_t *src, size_t len, struct hes_wcn_qmi_tlv *out)
{
	if (!src || !out || len < 3 || len > UINT16_MAX || !src[0])
		return 0;
	size_t n = get16(src + 1);
	if (!n || n > len - 3)
		return 0;
	*out = (struct hes_wcn_qmi_tlv){ src[0], src + 3, n };
	return n + 3;
}

static bool
data_port(uint32_t p)
{
	return p && p < HES_QRTR_CTRL_PORT;
}

static bool
config_valid(const struct hes_wcn_qmi_config *c)
{
	return c && data_port(c->port) && c->instance <= 0xffffffU && c->bdf &&
	       c->bdf_size && c->bdf_size <= UINT32_MAX && c->m3_size <= UINT32_MAX &&
	       !(c->m3_dma & 0xfffU) && hes_wcn_iova_span(c->m3_dma, c->m3_size);
}

bool
hes_wcn_qmi_init(struct hes_wcn_qmi *q, const struct hes_wcn_qmi_config *c,
                 const uint8_t *server, size_t len, uint16_t first_txn)
{
	struct hes_wcn_qrtr p;
	if (!q || !config_valid(c) || !first_txn || !hes_wcn_qrtr_decode(server, len, &p) ||
	    p.type != HES_QRTR_NEW_SERVER || p.len != 20 ||
	    p.src_port != HES_QRTR_CTRL_PORT || get32(p.payload) != HES_QRTR_NEW_SERVER ||
	    get32(p.payload + 4) != HES_WLFW_SERVICE ||
	    get32(p.payload + 8) != ((c->instance << 8) | 1U) ||
	    get32(p.payload + 12) != p.src_node || !data_port(get32(p.payload + 16)))
		return false;
	*q = (struct hes_wcn_qmi){
		.config = *c, .peer_node = p.src_node, .peer_port = get32(p.payload + 16),
		.phase = HES_WLFW_IND_REGISTER, .txn = first_txn
	};
	return true;
}

static bool
response_field(struct hes_wcn_qmi_msg *m, const struct hes_wcn_qmi_tlv *f)
{
	if (f->tag == 2) {
		if (f->len != 4)
			return false;
		m->result = get16(f->value);
		m->error = get16(f->value + 2);
		return m->result <= 1 && (m->result != 0) == (m->error != 0);
	}
	if (f->tag < 0x10)
		return false;
	if (m->id == HES_WLFW_IND_REGISTER && f->tag == 0x10)
		return f->len == 8;
	if (m->id == HES_WLFW_CAP) {
		switch (f->tag) {
		case 0x10: return f->len == 8; /* chip ID and family */
		case 0x11:
			if (f->len != 4)
				return false;
			m->has_board = true;
			m->board_id = get32(f->value);
			break;
		case 0x12: return f->len == 4; /* SoC ID */
		case 0x13: /* version, counted timestamp */
			return f->len >= 5 && f->len <= 37 && f->value[4] == f->len - 5;
		}
	}
	return true; /* bounded, unknown optional extension */
}

static bool
known_message(uint16_t id)
{
	return id == HES_WLFW_IND_REGISTER || id == HES_WLFW_CAP ||
	       id == HES_WLFW_BDF_DOWNLOAD || id == HES_WLFW_M3_INFO ||
	       id == HES_WLFW_WLAN_CFG || id == HES_WLFW_WLAN_MODE;
}

/* Validate the supported request profile, including the inner variable
 * array count. The segment count does not include its own two-byte prefix. */
static bool
request_fields(const struct hes_wcn_qmi_msg *m, const struct hes_wcn_qmi_tlv *fields,
               size_t count)
{
	const struct hes_wcn_qmi_tlv *f = fields;
	switch (m->id) {
	case HES_WLFW_IND_REGISTER:
		return count == 1 && f->tag == 0x10 && f->len == 1 && f->value[0] == 1;
	case HES_WLFW_CAP:
		return !count;
	case HES_WLFW_WLAN_CFG:
		return count == 1 && f->tag == 0x10 && f->len <= 16;
	case HES_WLFW_WLAN_MODE:
		return count == 1 && f->tag == 1 && f->len == 4 && !get32(f->value);
	case HES_WLFW_M3_INFO:
		return count == 2 && f[0].tag == 1 && f[0].len == 8 &&
		       f[1].tag == 2 && f[1].len == 4 && !(get64(f[0].value) & 0xfffU) &&
		       hes_wcn_iova_span(get64(f[0].value), get32(f[1].value));
	case HES_WLFW_BDF_DOWNLOAD: {
		const uint8_t tags[] = { 1, 0x10, 0x11, 0x12, 0x13, 0x14, 0x15 };
		const size_t sizes[] = { 1, 4, 4, 4, 0, 1, 1 };
		if (count != sizeof(tags))
			return false;
		for (size_t i = 0; i < count; ++i)
			if (f[i].tag != tags[i] || (sizes[i] && f[i].len != sizes[i]))
				return false;
		uint64_t offset = (uint64_t)get32(f[3].value) * HES_WLFW_BDF_BYTES;
		size_t n = f[4].len;
		uint32_t total = get32(f[2].value);
		return f[0].value[0] == 1 && n > 2 && n - 2 <= HES_WLFW_BDF_BYTES &&
		       get16(f[4].value) == n - 2 && offset + n - 2 <= total &&
		       (n - 2 == HES_WLFW_BDF_BYTES || offset + n - 2 == total) &&
		       f[5].value[0] == (offset + n - 2 == total) && !f[6].value[0];
	}
	default: return false;
	}
}

bool
hes_wcn_qmi_decode(const uint8_t *src, size_t len, struct hes_wcn_qmi_msg *out)
{
	struct hes_wcn_qmi_msg m = {0};
	struct hes_wcn_qrtr *p = &m.packet;
	if (!out || !hes_wcn_qrtr_decode(src, len, p) || p->type != HES_QRTR_DATA ||
	    !data_port(p->src_port) || !data_port(p->dst_port) || p->len < HES_QMI_HEADER_BYTES)
		return false;
	m.type = p->payload[0];
	m.txn = get16(p->payload + 1);
	m.id = get16(p->payload + 3);
	m.len = get16(p->payload + 5);
	m.tlvs = p->payload + HES_QMI_HEADER_BYTES;
	if ((m.type != HES_QMI_REQUEST && m.type != HES_QMI_RESPONSE) || !m.txn ||
	    !known_message(m.id) || m.len != p->len - HES_QMI_HEADER_BYTES)
		return false;

	uint8_t seen[32] = {0};
	struct hes_wcn_qmi_tlv fields[7];
	size_t count = 0;
	for (size_t at = 0; at < m.len;) {
		struct hes_wcn_qmi_tlv f;
		size_t n = hes_wcn_qmi_tlv_decode(m.tlvs + at, m.len - at, &f);
		if (!n || (seen[f.tag / 8] & (1U << (f.tag % 8))))
			return false;
		seen[f.tag / 8] |= (uint8_t)(1U << (f.tag % 8));
		if (m.type == HES_QMI_RESPONSE) {
			if (!response_field(&m, &f))
				return false;
		} else {
			if (count == sizeof(fields) / sizeof(fields[0]))
				return false;
			fields[count++] = f;
		}
		at += n;
	}
	if (m.type == HES_QMI_RESPONSE ? !(seen[0] & 4U) : !request_fields(&m, fields, count))
		return false;
	*out = m;
	return true;
}

static size_t
segment_bytes(const struct hes_wcn_qmi *q)
{
	if (q->acknowledged >= q->config.bdf_size || q->acknowledged % HES_WLFW_BDF_BYTES)
		return 0;
	size_t left = q->config.bdf_size - q->acknowledged;
	return left < HES_WLFW_BDF_BYTES ? left : HES_WLFW_BDF_BYTES;
}

size_t
hes_wcn_qmi_request(struct hes_wcn_qmi *q, uint8_t *dst, size_t cap)
{
	if (!q || !dst || q->waiting || !q->txn || !data_port(q->peer_port) ||
	    !config_valid(&q->config))
		return 0;
	const struct hes_wcn_qmi_config *c = &q->config;
	const uint8_t one = 1, zero = 0, version[] = "HES-W00";
	uint8_t a[8] = {0}, b[4], seg[4], end;
	struct hes_wcn_qmi_tlv fields[7];
	size_t count = 0, chunk = 0;
	switch (q->phase) {
	case HES_WLFW_IND_REGISTER:
		fields[count++] = (struct hes_wcn_qmi_tlv){ 0x10, &one, 1 };
		break;
	case HES_WLFW_CAP: break;
	case HES_WLFW_BDF_DOWNLOAD:
		chunk = segment_bytes(q);
		if (!chunk)
			return 0;
		put32(a, c->file_id);
		put32(b, (uint32_t)c->bdf_size);
		put32(seg, (uint32_t)(q->acknowledged / HES_WLFW_BDF_BYTES));
		end = chunk == c->bdf_size - q->acknowledged;
		fields[count++] = (struct hes_wcn_qmi_tlv){ 1, &one, 1 };
		fields[count++] = (struct hes_wcn_qmi_tlv){ 0x10, a, 4 };
		fields[count++] = (struct hes_wcn_qmi_tlv){ 0x11, b, 4 };
		fields[count++] = (struct hes_wcn_qmi_tlv){ 0x12, seg, 4 };
		fields[count++] = (struct hes_wcn_qmi_tlv){ 0x13, c->bdf + q->acknowledged, chunk };
		fields[count++] = (struct hes_wcn_qmi_tlv){ 0x14, &end, 1 };
		fields[count++] = (struct hes_wcn_qmi_tlv){ 0x15, &zero, 1 };
		break;
	case HES_WLFW_M3_INFO:
		put64(a, c->m3_dma);
		put32(b, (uint32_t)c->m3_size);
		fields[count++] = (struct hes_wcn_qmi_tlv){ 1, a, 8 };
		fields[count++] = (struct hes_wcn_qmi_tlv){ 2, b, 4 };
		break;
	case HES_WLFW_WLAN_CFG:
		fields[count++] = (struct hes_wcn_qmi_tlv){ 0x10, version, sizeof(version) - 1 };
		break;
	case HES_WLFW_WLAN_MODE:
		fields[count++] = (struct hes_wcn_qmi_tlv){ 1, a, 4 }; /* mission mode */
		break;
	default: return 0;
	}

	/* All fields are bounded above, including a single counted BDF slice.
	 * Reserve the entire padded packet before writing even the first byte. */
	size_t body = chunk ? 2 : 0;
	for (size_t i = 0; i < count; ++i)
		body += 3 + fields[i].len;
	size_t payload = HES_QMI_HEADER_BYTES + body;
	if (cap < HES_QRTR_HEADER_BYTES + ((payload + 3) & ~(size_t)3))
		return 0;

	uint8_t *h = dst + HES_QRTR_HEADER_BYTES;
	h[0] = HES_QMI_REQUEST;
	put16(h + 1, q->txn);
	put16(h + 3, (uint16_t)q->phase);
	put16(h + 5, (uint16_t)body);
	size_t at = HES_QMI_HEADER_BYTES;
	for (size_t i = 0; i < count; ++i) {
		if (fields[i].tag == 0x13) {
			h[at] = 0x13;
			put16(h + at + 1, (uint16_t)(chunk + 2));
			put16(h + at + 3, (uint16_t)chunk);
			for (size_t j = 0; j < chunk; ++j)
				h[at + 5 + j] = fields[i].value[j];
			at += chunk + 5;
		} else {
			at += hes_wcn_qmi_tlv_encode(h + at, payload - at, &fields[i]);
		}
	}
	const struct hes_wcn_qrtr packet = {
		HES_QRTR_DATA, c->node, c->port, q->peer_node, q->peer_port, false, h, payload
	};
	q->waiting = true;
	return hes_wcn_qrtr_encode(dst, cap, &packet);
}

bool
hes_wcn_qmi_response(struct hes_wcn_qmi *q, const uint8_t *src, size_t len)
{
	struct hes_wcn_qmi_msg m;
	if (!q || !q->waiting || !config_valid(&q->config) || !hes_wcn_qmi_decode(src, len, &m) ||
	    m.type != HES_QMI_RESPONSE || m.txn != q->txn || m.id != q->phase ||
	    m.packet.src_node != q->peer_node || m.packet.src_port != q->peer_port ||
	    m.packet.dst_node != q->config.node || m.packet.dst_port != q->config.port)
		return false;
	if (m.result) {
		q->phase = HES_WLFW_FAILED;
		q->error = m.error;
	} else {
		switch (q->phase) {
		case HES_WLFW_IND_REGISTER: q->phase = HES_WLFW_CAP; break;
		case HES_WLFW_CAP:
			q->has_board = m.has_board;
			q->board_id = m.board_id;
			q->phase = HES_WLFW_BDF_DOWNLOAD;
			break;
		case HES_WLFW_BDF_DOWNLOAD: {
			size_t n = segment_bytes(q);
			if (!n)
				return false;
			q->acknowledged += n;
			if (q->acknowledged == q->config.bdf_size)
				q->phase = HES_WLFW_M3_INFO;
			break;
		}
		case HES_WLFW_M3_INFO: q->phase = HES_WLFW_WLAN_CFG; break;
		case HES_WLFW_WLAN_CFG: q->phase = HES_WLFW_WLAN_MODE; break;
		case HES_WLFW_WLAN_MODE: q->phase = HES_WLFW_DONE; break;
		default: return false;
		}
	}
	q->waiting = false;
	q->txn = q->txn == UINT16_MAX ? 1 : (uint16_t)(q->txn + 1);
	return true;
}
