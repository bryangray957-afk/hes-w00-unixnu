/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#include "HesWcn7850Qmi.h"
#include "HesWcn7850Wire.h"

#include <string.h>

#define WLFW_QMI_TLV_HEADER 3U
#define WLFW_MEM_SEG_BASE 9U
#define WLFW_MEM_CFG_BYTES 13U
#define WLFW_RESP_MEM_SEG 17U
#define WLFW_REQUEST_FIELDS 7U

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
	       !(c->m3_dma & (HES_WLFW_MEM_ALIGN - 1U)) &&
	       hes_wcn_iova_span(c->m3_dma, c->m3_size);
}

/* Validate a QRTR NEW_SERVER payload without allocating a full QMI state. */
static bool
service_announcement(const struct hes_wcn_qmi_config *c, const uint8_t *server,
                     size_t len, uint32_t *peer_node, uint32_t *peer_port)
{
	struct hes_wcn_qrtr p;
	if (!config_valid(c) || !hes_wcn_qrtr_decode(server, len, &p) ||
	    p.type != HES_QRTR_NEW_SERVER || p.len != 20 ||
	    p.src_port != HES_QRTR_CTRL_PORT || get32(p.payload) != HES_QRTR_NEW_SERVER ||
	    get32(p.payload + 4) != HES_WLFW_SERVICE ||
	    get32(p.payload + 8) != ((c->instance << 8) | 1U) ||
	    get32(p.payload + 12) != p.src_node || !data_port(get32(p.payload + 16)))
		return false;
	*peer_node = p.src_node;
	*peer_port = get32(p.payload + 16);
	return true;
}

bool
hes_wcn_qmi_server(const struct hes_wcn_qmi_config *c, const uint8_t *server, size_t len)
{
	uint32_t node, port;
	return service_announcement(c, server, len, &node, &port);
}

bool
hes_wcn_qmi_fresh(const struct hes_wcn_qmi *q)
{
	return q && q->config.node == 0 && q->config.port == 0 &&
	       q->config.instance == 0 && q->config.bdf == NULL &&
	       q->config.bdf_size == 0 && q->config.file_id == 0 &&
	       q->config.m3_dma == 0 && q->config.m3_size == 0 &&
	       q->config.mem_owner == NULL && q->peer_node == 0 &&
	       q->peer_port == 0 && q->phase == HES_WLFW_UNINIT &&
	       q->txn == 0 && q->error == 0 && !q->waiting && !q->has_board &&
	       q->board_id == 0 && q->acknowledged == 0 &&
	       !q->mem_requested && !q->mem_acknowledged &&
	       !q->fw_mem_ready && !q->fw_ready && q->mem_count == 0;
}

bool
hes_wcn_qmi_init(struct hes_wcn_qmi *q, const struct hes_wcn_qmi_config *c,
                 const uint8_t *server, size_t len, uint16_t first_txn)
{
	uint32_t node, port;
	if (!q || !first_txn || !service_announcement(c, server, len, &node, &port) ||
	    !hes_wcn_qmi_fresh(q))
		return false;
	memset(q, 0, sizeof(*q));
	q->config = *c;
	q->peer_node = node;
	q->peer_port = port;
	q->phase = HES_WLFW_IND_REGISTER;
	q->txn = first_txn;
	return true;
}

bool
hes_wcn_qmi_indication_id(uint16_t id)
{
	return id == HES_WLFW_REQUEST_MEM || id == HES_WLFW_FW_MEM_READY ||
	       id == HES_WLFW_FW_READY;
}

bool
hes_wcn_qmi_mem_type_supported(int32_t type)
{
	return type == HES_WLFW_MEM_HOST_DDR || type == HES_WLFW_MEM_M3_DUMP ||
	       type == HES_WLFW_MEM_CALDB || type == HES_WLFW_MEM_PAGEABLE;
}

static bool
known_request_id(uint16_t id)
{
	return id == HES_WLFW_IND_REGISTER || id == HES_WLFW_HOST_CAP ||
	       id == HES_WLFW_CAP || id == HES_WLFW_BDF_DOWNLOAD ||
	       id == HES_WLFW_M3_INFO || id == HES_WLFW_WLAN_INI ||
	       id == HES_WLFW_WLAN_CFG || id == HES_WLFW_WLAN_MODE ||
	       id == HES_WLFW_RESPOND_MEM;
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
	if (m->id == HES_WLFW_IND_REGISTER)
		return f->tag == 0x10 && f->len == 8; /* optional fw_status */
	if (m->id == HES_WLFW_HOST_CAP || m->id == HES_WLFW_RESPOND_MEM ||
	    m->id == HES_WLFW_WLAN_INI || m->id == HES_WLFW_WLAN_CFG ||
	    m->id == HES_WLFW_WLAN_MODE || m->id == HES_WLFW_M3_INFO ||
	    m->id == HES_WLFW_BDF_DOWNLOAD)
		return false; /* these response definitions contain only result */
	if (m->id == HES_WLFW_CAP) {
		switch (f->tag) {
		case 0x10: return f->len == 8; /* chip ID and family */
		case 0x11:
			if (f->len != 4)
				return false;
			m->has_board = true;
			m->board_id = get32(f->value);
			return true;
		case 0x12: return f->len == 4; /* SoC ID */
		case 0x13: /* version, counted timestamp */
			return f->len >= 5 && f->len <= 37 && f->value[4] == f->len - 5;
		default: return true; /* bounded, optional cap response extension */
		}
	}
	return false;
}

static bool
request_mem_valid(const uint8_t *value, size_t len, uint8_t *count_out)
{
	if (!value || len < 1)
		return false;
	const uint8_t count = value[0];
	if (!count || count > HES_WLFW_MAX_MEM_SEGS)
		return false;
	size_t at = 1;
	for (unsigned i = 0; i < count; ++i) {
		if (len - at < WLFW_MEM_SEG_BASE)
			return false;
		const uint8_t cfgs = value[at + 8];
		if (cfgs > HES_WLFW_MAX_MEM_CFG)
			return false;
		const size_t seg = WLFW_MEM_SEG_BASE + (size_t)cfgs * WLFW_MEM_CFG_BYTES;
		if (len - at < seg || !get32(value + at))
			return false;
		const uint32_t seg_size = get32(value + at);
		size_t cfg = at + WLFW_MEM_SEG_BASE;
		for (unsigned j = 0; j < cfgs; ++j, cfg += WLFW_MEM_CFG_BYTES) {
			const uint64_t off = get64(value + cfg);
			const uint32_t size = get32(value + cfg + 8);
			if (value[cfg + 12] > 1 || (size && off > UINT64_MAX - size) ||
			    off > seg_size || (size && size > seg_size - (uint32_t)off))
				return false;
		}
		at += seg;
	}
	if (at != len)
		return false;
	if (count_out)
		*count_out = count;
	return true;
}

static bool
respond_mem_valid(const uint8_t *value, size_t len)
{
	if (!value || len < 1)
		return false;
	const uint8_t count = value[0];
	if (!count || count > HES_WLFW_MAX_MEM_SEGS ||
	    len != 1 + (size_t)count * WLFW_RESP_MEM_SEG)
		return false;
	for (unsigned i = 0; i < count; ++i) {
		const uint8_t *s = value + 1 + (size_t)i * WLFW_RESP_MEM_SEG;
		const uint64_t addr = get64(s);
		const uint32_t size = get32(s + 8);
		const int32_t type = (int32_t)get32(s + 12);
		if ((addr & (HES_WLFW_MEM_ALIGN - 1U)) || !size ||
		    !hes_wcn_qmi_mem_type_supported(type) || s[16] > 1 ||
		    !hes_wcn_iova_span(addr, size))
			return false;
	}
	return true;
}

/* Validate the supported request profile, including the inner variable
 * array count. The segment count does not include its own two-byte prefix. */
static bool
request_fields(const struct hes_wcn_qmi_msg *m, const struct hes_wcn_qmi_tlv *fields,
               size_t count)
{
	const struct hes_wcn_qmi_tlv *f = fields;
	switch (m->id) {
	case HES_WLFW_IND_REGISTER: {
		const uint8_t tags[] = { 0x10, 0x15, 0x16, 0x17, 0x18, 0x1b };
		if (count != sizeof(tags))
			return false;
		for (size_t i = 0; i < count; ++i) {
			if (f[i].tag != tags[i])
				return false;
			if (i == 1) {
				if (f[i].len != 4 || get32(f[i].value) != HES_WLFW_CLIENT_ID)
					return false;
			} else if (f[i].len != 1 || f[i].value[0] != 1) {
				return false;
			}
		}
		return true;
	}
	case HES_WLFW_HOST_CAP: {
		const uint8_t tags[] = { 0x10, 0x14, 0x16, 0x17, 0x1a, 0x1c };
		const uint8_t values[] = { 1, 1, 1, 1, 0, 0 };
		if (count != sizeof(tags))
			return false;
		for (size_t i = 0; i < count; ++i) {
			if (f[i].tag != tags[i])
				return false;
			if (i == 0) {
				if (f[i].len != 4 || get32(f[i].value) != 1)
					return false;
			} else if (f[i].len != 1 || f[i].value[0] != values[i]) {
				return false;
			}
		}
		return true;
	}
	case HES_WLFW_CAP:
		return !count;
	case HES_WLFW_RESPOND_MEM:
		return count == 1 && f->tag == 1 && respond_mem_valid(f->value, f->len);
	case HES_WLFW_WLAN_INI:
		return count == 1 && f->tag == 0x10 && f->len == 1 && f->value[0] == 1;
	case HES_WLFW_WLAN_CFG:
		return count == 1 && f->tag == 0x10 && f->len <= 16;
	case HES_WLFW_WLAN_MODE:
		return count == 1 && f->tag == 1 && f->len == 4 && !get32(f->value);
	case HES_WLFW_M3_INFO:
		return count == 2 && f[0].tag == 1 && f[0].len == 8 &&
		       f[1].tag == 2 && f[1].len == 4 &&
		       !(get64(f[0].value) & (HES_WLFW_MEM_ALIGN - 1U)) &&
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

static bool
indication_fields(struct hes_wcn_qmi_msg *m, const struct hes_wcn_qmi_tlv *fields,
                  size_t count)
{
	switch (m->id) {
	case HES_WLFW_REQUEST_MEM:
		if (count != 1 || fields[0].tag != 1 ||
		    !request_mem_valid(fields[0].value, fields[0].len, &m->mem_count))
			return false;
		m->mem = fields[0].value;
		m->mem_len = fields[0].len;
		return true;
	case HES_WLFW_FW_MEM_READY:
	case HES_WLFW_FW_READY:
		return count == 0;
	default:
		return false;
	}
}

bool
hes_wcn_qmi_decode(const uint8_t *src, size_t len, struct hes_wcn_qmi_msg *out)
{
	struct hes_wcn_qmi_msg m = {0};
	struct hes_wcn_qrtr *p = &m.packet;
	if (!out || !hes_wcn_qrtr_decode(src, len, p) || p->type != HES_QRTR_DATA ||
	    !data_port(p->src_port) || !data_port(p->dst_port) ||
	    p->len < HES_QMI_HEADER_BYTES)
		return false;
	m.type = p->payload[0];
	m.txn = get16(p->payload + 1);
	m.id = get16(p->payload + 3);
	m.len = get16(p->payload + 5);
	m.tlvs = p->payload + HES_QMI_HEADER_BYTES;
	const bool request = m.type == HES_QMI_REQUEST;
	const bool response = m.type == HES_QMI_RESPONSE;
	const bool indication = m.type == HES_QMI_INDICATION;
	if ((!request && !response && !indication) ||
	    (indication ? m.txn != 0 : !m.txn) ||
	    (indication ? !hes_wcn_qmi_indication_id(m.id) : !known_request_id(m.id)) ||
	    m.len != p->len - HES_QMI_HEADER_BYTES)
		return false;

	uint8_t seen[32] = {0};
	struct hes_wcn_qmi_tlv fields[WLFW_REQUEST_FIELDS];
	size_t count = 0;
	for (size_t at = 0; at < m.len;) {
		struct hes_wcn_qmi_tlv f;
		size_t n = hes_wcn_qmi_tlv_decode(m.tlvs + at, m.len - at, &f);
		if (!n || (seen[f.tag / 8] & (1U << (f.tag % 8))))
			return false;
		seen[f.tag / 8] |= (uint8_t)(1U << (f.tag % 8));
		if (response) {
			if (!response_field(&m, &f))
				return false;
		} else {
			if (count == WLFW_REQUEST_FIELDS)
				return false;
			fields[count++] = f;
		}
		at += n;
	}
	if (response) {
		if (!(seen[0] & 4U))
			return false;
	} else if (request) {
		if (!request_fields(&m, fields, count))
			return false;
	} else if (!indication_fields(&m, fields, count)) {
		return false;
	}
	*out = m;
	return true;
}

bool
hes_wcn_qmi_mem_begin(const struct hes_wcn_qmi_msg *msg, struct hes_wcn_qmi_mem_iter *it)
{
	if (!msg || !it || !msg->mem || msg->mem_len < 1 || !msg->mem_count ||
	    msg->mem_count > HES_WLFW_MAX_MEM_SEGS || msg->mem[0] != msg->mem_count)
		return false;
	*it = (struct hes_wcn_qmi_mem_iter){
		.at = msg->mem + 1, .left = msg->mem_len - 1,
		.count = msg->mem_count, .index = 0
	};
	return true;
}

bool
hes_wcn_qmi_mem_next(struct hes_wcn_qmi_mem_iter *it, struct hes_wcn_qmi_mem_req *out)
{
	if (!it || !out || it->index >= it->count || !it->at ||
	    it->left < WLFW_MEM_SEG_BASE)
		return false;
	const uint8_t cfgs = it->at[8];
	if (cfgs > HES_WLFW_MAX_MEM_CFG)
		return false;
	const size_t seg = WLFW_MEM_SEG_BASE + (size_t)cfgs * WLFW_MEM_CFG_BYTES;
	if (it->left < seg)
		return false;
	struct hes_wcn_qmi_mem_req r = {0};
	r.size = get32(it->at);
	r.type = (int32_t)get32(it->at + 4);
	r.cfg_count = cfgs;
	for (unsigned i = 0; i < cfgs; ++i) {
		const uint8_t *c = it->at + WLFW_MEM_SEG_BASE +
		                   (size_t)i * WLFW_MEM_CFG_BYTES;
		r.cfg[i].offset = get64(c);
		r.cfg[i].size = get32(c + 8);
		r.cfg[i].secure = c[12];
	}
	it->at += seg;
	it->left -= seg;
	++it->index;
	*out = r;
	return true;
}

static bool
request_phase(enum hes_wcn_wlfw phase)
{
	return phase == HES_WLFW_IND_REGISTER || phase == HES_WLFW_HOST_CAP ||
	       phase == HES_WLFW_CAP || phase == HES_WLFW_RESPOND_MEM ||
	       phase == HES_WLFW_BDF_DOWNLOAD || phase == HES_WLFW_M3_INFO ||
	       phase == HES_WLFW_WLAN_INI || phase == HES_WLFW_WLAN_CFG ||
	       phase == HES_WLFW_WLAN_MODE;
}

bool
hes_wcn_qmi_can_request(const struct hes_wcn_qmi *q)
{
	return q && !q->waiting && q->txn && request_phase(q->phase) &&
	       config_valid(&q->config);
}

bool
hes_wcn_qmi_awaiting_indication(const struct hes_wcn_qmi *q)
{
	if (!q || q->waiting || !q->txn || !config_valid(&q->config))
		return false;
	switch (q->phase) {
	case HES_WLFW_WAIT_REQUEST_MEM:
		return !q->mem_requested;
	case HES_WLFW_WAIT_FW_MEM_READY:
		return q->mem_requested && q->mem_acknowledged &&
		       q->mem_count && !q->fw_mem_ready;
	case HES_WLFW_WAIT_FW_READY:
		return q->mem_requested && q->mem_acknowledged && q->fw_mem_ready &&
		       !q->fw_ready && q->acknowledged == q->config.bdf_size;
	default:
		return false;
	}
}

static size_t
segment_bytes(const struct hes_wcn_qmi *q)
{
	if (q->acknowledged >= q->config.bdf_size || q->acknowledged % HES_WLFW_BDF_BYTES)
		return 0;
	size_t left = q->config.bdf_size - q->acknowledged;
	return left < HES_WLFW_BDF_BYTES ? left : HES_WLFW_BDF_BYTES;
}

static size_t
padded_qrtr_size(size_t payload)
{
	return HES_QRTR_HEADER_BYTES + ((payload + 3) & ~(size_t)3);
}

size_t
hes_wcn_qmi_request(struct hes_wcn_qmi *q, uint8_t *dst, size_t cap)
{
	if (!q || !dst || !hes_wcn_qmi_can_request(q) || !data_port(q->peer_port))
		return 0;
	const struct hes_wcn_qmi_config *c = &q->config;
	const uint8_t one = 1, zero = 0, version[] = "HES-W00";
	uint8_t a[8] = {0}, b[4], cid[4], seg[4], end;
	struct hes_wcn_qmi_tlv fields[WLFW_REQUEST_FIELDS];
	size_t count = 0, chunk = 0;

	if (q->phase == HES_WLFW_RESPOND_MEM) {
		if (!q->mem_requested || !q->mem_count ||
		    q->mem_count > HES_WLFW_MAX_MEM_SEGS)
			return 0;
		const size_t body = WLFW_QMI_TLV_HEADER + 1 +
		                    (size_t)q->mem_count * WLFW_RESP_MEM_SEG;
		const size_t payload = HES_QMI_HEADER_BYTES + body;
		if (cap < padded_qrtr_size(payload))
			return 0;
		uint8_t *h = dst + HES_QRTR_HEADER_BYTES;
		h[0] = HES_QMI_REQUEST;
		put16(h + 1, q->txn);
		put16(h + 3, HES_WLFW_RESPOND_MEM);
		put16(h + 5, (uint16_t)body);
		uint8_t *t = h + HES_QMI_HEADER_BYTES;
		t[0] = 1;
		put16(t + 1, (uint16_t)(1 + (size_t)q->mem_count * WLFW_RESP_MEM_SEG));
		t[3] = q->mem_count;
		for (unsigned i = 0; i < q->mem_count; ++i) {
			uint8_t *s = t + 4 + (size_t)i * WLFW_RESP_MEM_SEG;
			put64(s, q->mem[i].dma);
			put32(s + 8, q->mem_size[i]);
			put32(s + 12, (uint32_t)q->mem[i].type);
			s[16] = 0;
		}
		const struct hes_wcn_qrtr packet = {
			HES_QRTR_DATA, c->node, c->port, q->peer_node, q->peer_port,
			false, h, payload
		};
		const size_t total = hes_wcn_qrtr_encode(dst, cap, &packet);
		if (!total)
			return 0;
		q->waiting = true;
		return total;
	}

	switch (q->phase) {
	case HES_WLFW_IND_REGISTER:
		put32(cid, HES_WLFW_CLIENT_ID);
		fields[count++] = (struct hes_wcn_qmi_tlv){ 0x10, &one, 1 };
		fields[count++] = (struct hes_wcn_qmi_tlv){ 0x15, cid, 4 };
		fields[count++] = (struct hes_wcn_qmi_tlv){ 0x16, &one, 1 };
		fields[count++] = (struct hes_wcn_qmi_tlv){ 0x17, &one, 1 };
		fields[count++] = (struct hes_wcn_qmi_tlv){ 0x18, &one, 1 };
		fields[count++] = (struct hes_wcn_qmi_tlv){ 0x1b, &one, 1 };
		break;
	case HES_WLFW_HOST_CAP:
		put32(a, 1);
		fields[count++] = (struct hes_wcn_qmi_tlv){ 0x10, a, 4 }; /* num_clients */
		fields[count++] = (struct hes_wcn_qmi_tlv){ 0x14, &one, 1 }; /* bdf_support */
		fields[count++] = (struct hes_wcn_qmi_tlv){ 0x16, &one, 1 }; /* m3_support */
		fields[count++] = (struct hes_wcn_qmi_tlv){ 0x17, &one, 1 }; /* m3_cache_support */
		fields[count++] = (struct hes_wcn_qmi_tlv){ 0x1a, &zero, 1 }; /* cal_done */
		fields[count++] = (struct hes_wcn_qmi_tlv){ 0x1c, &zero, 1 }; /* mem_cfg_mode */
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
	case HES_WLFW_WLAN_INI:
		fields[count++] = (struct hes_wcn_qmi_tlv){ 0x10, &one, 1 };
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
		body += WLFW_QMI_TLV_HEADER + fields[i].len;
	const size_t payload = HES_QMI_HEADER_BYTES + body;
	if (cap < padded_qrtr_size(payload))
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
	const size_t total = hes_wcn_qrtr_encode(dst, cap, &packet);
	if (!total)
		return 0;
	q->waiting = true;
	return total;
}

static void
fail_local(struct hes_wcn_qmi *q)
{
	q->phase = HES_WLFW_FAILED;
	q->error = HES_WLFW_ERROR_LOCAL;
	q->waiting = false;
}

static bool
overlap(uint64_t a, uint64_t n, uint64_t b, uint64_t m)
{
	return a < b + m && b < a + n;
}

static bool
grant_valid(const struct hes_wcn_qmi *q, unsigned index,
            const struct hes_wcn_qmi_mem_req *req,
            const struct hes_wcn_qmi_mem_grant *g)
{
	if (g->type != req->type || (g->dma & (HES_WLFW_MEM_ALIGN - 1U)) ||
	    !g->size || g->size < req->size || !hes_wcn_iova_span(g->dma, g->size))
		return false;
	if (overlap(g->dma, g->size, q->config.m3_dma, q->config.m3_size))
		return false;
	for (unsigned i = 0; i < index; ++i)
		if (overlap(g->dma, g->size, q->mem[i].dma, q->mem[i].size))
			return false;
	return true;
}

static bool
mem_req_policy_ok(const struct hes_wcn_qmi_mem_req *req)
{
	if (!hes_wcn_qmi_mem_type_supported(req->type) || !req->size ||
	    req->cfg_count > HES_WLFW_MAX_MEM_CFG)
		return false;
	for (unsigned i = 0; i < req->cfg_count; ++i) {
		const struct hes_wcn_qmi_mem_cfg *cfg = &req->cfg[i];
		if (cfg->secure > 1 || (cfg->size && cfg->offset > UINT64_MAX - cfg->size) ||
		    cfg->offset > req->size ||
		    (cfg->size && cfg->size > req->size - (uint32_t)cfg->offset))
			return false;
	}
	return true;
}

static bool
accept_request_mem(struct hes_wcn_qmi *q, const struct hes_wcn_qmi_msg *m)
{
	if (q->mem_requested || q->phase != HES_WLFW_WAIT_REQUEST_MEM || q->waiting)
		return false;
	const struct hes_wcn_qmi_mem_owner *owner = q->config.mem_owner;
	if (!owner || !owner->grant) {
		fail_local(q);
		return false;
	}

	struct hes_wcn_qmi_mem_iter it;
	struct hes_wcn_qmi_mem_req req;
	if (!hes_wcn_qmi_mem_begin(m, &it)) {
		fail_local(q);
		return false;
	}
	unsigned checked = 0;
	while (hes_wcn_qmi_mem_next(&it, &req)) {
		if (!mem_req_policy_ok(&req)) {
			fail_local(q);
			return false;
		}
		++checked;
	}
	if (checked != m->mem_count || !checked) {
		fail_local(q);
		return false;
	}
	if (!hes_wcn_qmi_mem_begin(m, &it)) {
		fail_local(q);
		return false;
	}
	while (hes_wcn_qmi_mem_next(&it, &req)) {
		struct hes_wcn_qmi_mem_grant g = {0};
		if (!owner->grant(owner->ctx, &req, &g)) {
			fail_local(q);
			return false;
		}
		if (q->mem_count >= HES_WLFW_MAX_MEM_SEGS) {
			fail_local(q);
			return false;
		}
		const unsigned index = q->mem_count++;
		q->mem[index] = g;
		q->mem_size[index] = req.size;
		if (!grant_valid(q, index, &req, &g)) {
			fail_local(q);
			return false;
		}
	}
	if (q->mem_count != m->mem_count || !q->mem_count) {
		fail_local(q);
		return false;
	}
	q->mem_requested = true;
	q->phase = HES_WLFW_RESPOND_MEM;
	return true;
}

bool
hes_wcn_qmi_indication(struct hes_wcn_qmi *q, const uint8_t *src, size_t len)
{
	struct hes_wcn_qmi_msg m;
	if (!q || !q->txn || !config_valid(&q->config) ||
	    !hes_wcn_qmi_decode(src, len, &m) || m.type != HES_QMI_INDICATION ||
	    m.txn != 0 || m.packet.src_node != q->peer_node ||
	    m.packet.src_port != q->peer_port || m.packet.dst_node != q->config.node ||
	    m.packet.dst_port != q->config.port)
		return false;
	switch (m.id) {
	case HES_WLFW_REQUEST_MEM:
		return accept_request_mem(q, &m);
	case HES_WLFW_FW_MEM_READY:
		if (q->phase != HES_WLFW_WAIT_FW_MEM_READY || q->waiting ||
		    q->fw_mem_ready || !q->mem_requested || !q->mem_acknowledged ||
		    !q->mem_count)
			return false;
		q->fw_mem_ready = true;
		q->acknowledged = 0;
		q->phase = HES_WLFW_CAP;
		return true;
	case HES_WLFW_FW_READY:
		if (q->phase != HES_WLFW_WAIT_FW_READY || q->waiting || q->fw_ready ||
		    !q->mem_requested || !q->mem_acknowledged || !q->fw_mem_ready ||
		    q->acknowledged != q->config.bdf_size)
			return false;
		q->fw_ready = true;
		q->phase = HES_WLFW_WLAN_INI;
		return true;
	default:
		return false;
	}
}

bool
hes_wcn_qmi_response(struct hes_wcn_qmi *q, const uint8_t *src, size_t len)
{
	struct hes_wcn_qmi_msg m;
	if (!q || !q->waiting || !request_phase(q->phase) || !config_valid(&q->config) ||
	    !hes_wcn_qmi_decode(src, len, &m) || m.type != HES_QMI_RESPONSE ||
	    m.txn != q->txn || m.id != q->phase ||
	    m.packet.src_node != q->peer_node || m.packet.src_port != q->peer_port ||
	    m.packet.dst_node != q->config.node || m.packet.dst_port != q->config.port)
		return false;
	if (m.result) {
		q->phase = HES_WLFW_FAILED;
		q->error = m.error;
	} else {
		switch (q->phase) {
		case HES_WLFW_IND_REGISTER:
			q->phase = HES_WLFW_HOST_CAP;
			break;
		case HES_WLFW_HOST_CAP:
			q->phase = HES_WLFW_WAIT_REQUEST_MEM;
			break;
		case HES_WLFW_RESPOND_MEM:
			if (!q->mem_requested || !q->mem_count || q->fw_mem_ready)
				return false;
			q->mem_acknowledged = true;
			q->phase = HES_WLFW_WAIT_FW_MEM_READY;
			break;
		case HES_WLFW_CAP:
			if (!q->mem_requested || !q->mem_acknowledged ||
			    !q->fw_mem_ready || q->acknowledged)
				return false;
			q->has_board = m.has_board;
			q->board_id = m.board_id;
			q->phase = HES_WLFW_BDF_DOWNLOAD;
			break;
		case HES_WLFW_BDF_DOWNLOAD: {
			size_t n = segment_bytes(q);
			if (!n || !q->mem_requested || !q->mem_acknowledged ||
			    !q->fw_mem_ready)
				return false;
			q->acknowledged += n;
			if (q->acknowledged == q->config.bdf_size)
				q->phase = HES_WLFW_M3_INFO;
			break;
		}
		case HES_WLFW_M3_INFO:
			if (!q->mem_requested || !q->mem_acknowledged || !q->fw_mem_ready ||
			    q->acknowledged != q->config.bdf_size)
				return false;
			q->phase = HES_WLFW_WAIT_FW_READY;
			break;
		case HES_WLFW_WLAN_INI:
			if (!q->fw_ready)
				return false;
			q->phase = HES_WLFW_WLAN_CFG;
			break;
		case HES_WLFW_WLAN_CFG:
			if (!q->fw_ready)
				return false;
			q->phase = HES_WLFW_WLAN_MODE;
			break;
		case HES_WLFW_WLAN_MODE:
			if (!q->fw_ready)
				return false;
			q->phase = HES_WLFW_DONE;
			break;
		default:
			return false;
		}
	}
	q->waiting = false;
	q->txn = q->txn == UINT16_MAX ? 1 : (uint16_t)(q->txn + 1);
	return true;
}

bool
hes_wcn_qmi_retire_memory(struct hes_wcn_qmi *q, bool dma_quiesced)
{
	if (!q || !dma_quiesced || q->mem_count > HES_WLFW_MAX_MEM_SEGS)
		return false;
	const struct hes_wcn_qmi_mem_owner *owner = q->config.mem_owner;
	if (q->mem_count && owner && owner->release)
		for (unsigned i = 0; i < q->mem_count; ++i)
			owner->release(owner->ctx, &q->mem[i]);
	/* Release was explicitly authorized by the caller after DMA quiesce.
	 * Invalidate the complete handshake/readiness/RPC state, not just the
	 * grant list; a fresh setup must call hes_wcn_qmi_init() again. */
	memset(q, 0, sizeof(*q));
	return true;
}
