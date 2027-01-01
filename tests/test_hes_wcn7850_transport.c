/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#include "HesWcn7850Transport.h"
#include "HesWcn7850Hw.h"
#include "HesWcn7850Wire.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Device model consumes the published DMA contexts/TREs and writes wire
 * completions, not host runtime indices. It builds independent QRTR/QMI v1
 * fixtures and validates the exact WLFW request sequence and fields rather
 * than using the production QMI encoder/decoder for replies. All startup,
 * completion, polling and WLFW state-machine functions below are the
 * production C functions. These tests cannot establish ownership, cache
 * coherence or real RF I/O. */
enum fault {
	NORMAL, NO_EE, BAD_EE, NO_COMMAND, BAD_COMMAND, COMMAND_WRONG_ER, COMMAND_BAD_PTR,
	BAD_PRODUCER, PRODUCER_IO, NO_TX, SHORT_TX, RX_OVERFLOW, RX_OVERSIZE, RX_BAD_PTR,
	BAD_PACKET, NO_SERVER, WRONG_SERVER, NO_REPLY, BAD_TXN, DEL_SERVER,
	CLOCK_BACK, CLOCK_STOP, STALE_THEN_REPLY, NEGATIVE_REPLY
};
enum early {
	EARLY_REQ_BEFORE_REG = 1U << 0,
	EARLY_REQ_BEFORE_HOST = 1U << 1,
	EARLY_FWMEM_BEFORE_RESP = 1U << 2,
	EARLY_FWREADY_BEFORE_M3 = 1U << 3,
	EARLY_WRONG_PEER = 1U << 4,
	EARLY_DUPLICATE_FWREADY = 1U << 5,
	EARLY_UNEXPECTED_FWMEM = 1U << 6,
	EARLY_FLOOD = 1U << 7,
	EARLY_DUPLICATE_REQ = 1U << 8
};
enum owner_mode { OWNER_OK, OWNER_REFUSE, OWNER_PARTIAL, OWNER_BAD_ALIGN };

static const uint32_t test_mem_sizes[2] = { 4096, 8192 };
static const int32_t test_mem_types[2] = { HES_WLFW_MEM_HOST_DDR, HES_WLFW_MEM_CALDB };

struct test_owner {
	enum owner_mode mode;
	unsigned calls, granted, releases;
};
struct datagram { uint8_t data[512]; size_t bytes; };
struct device {
	struct hes_wcn_dma_layout layout;
	struct hes_wcn_runtime rt;
	struct hes_wcn_transport transport;
	struct hes_wcn_fw_plan plan;
	struct hes_wcn_qmi_config client;
	struct test_owner owner;
	struct hes_wcn_qmi_mem_owner mem_owner;
	uint8_t *arena, *bdf;
	uint32_t produced[HES_RING_COUNT], released[HES_RING_COUNT], consumed[HES_RING_COUNT];
	struct datagram queue[8];
	unsigned qread, qwrite, polls, writes, fail_write, requests, resumes, hellos;
	uint64_t now, rx_slot, rx_dma;
	uint16_t rx_cap;
	bool rx_posted;
	unsigned wire_format; /* 0: v1, 1: compact, 2: legacy destination, 3: mixed */
	enum fault fault;
	unsigned early_mask;
	unsigned flood_count;
	bool expect_old_order, order_refused, wire_invalid;
	uint16_t fail_req_id;
	bool suppress_req_mem, suppress_fwmem, suppress_fwready;
	bool req_mem_sent, fwmem_sent, fwready_sent;
	unsigned step, bdf_done;
	uint16_t observed[256];
	unsigned observed_count;
};

static bool owner_grant(void *ctx, const struct hes_wcn_qmi_mem_req *req,
                        struct hes_wcn_qmi_mem_grant *out)
{
	struct test_owner *o = ctx;
	const unsigned call = o->calls++;
	if (o->mode == OWNER_REFUSE || (o->mode == OWNER_PARTIAL && call != 0))
		return false;
	assert(call < 2 && req->type == test_mem_types[call] &&
	       req->size == test_mem_sizes[call]);
	out->dma = UINT64_C(0x9a000000) + (uint64_t)call * 0x10000U;
	out->size = req->size;
	out->type = req->type;
	if (o->mode == OWNER_BAD_ALIGN)
		out->dma += 1;
	++o->granted;
	return true;
}
static void owner_release(void *ctx, const struct hes_wcn_qmi_mem_grant *g)
{
	struct test_owner *o = ctx;
	assert(g && g->dma && g->size && g->type);
	++o->releases;
}

static uint8_t *mem(struct device *d, enum hes_wcn_dma_region id)
{
	return d->arena + d->layout.region[id].offset;
}
static uint8_t *ctxt(struct device *d, enum hes_wcn_ring_id id)
{
	if (id == HES_RING_COMMAND) return mem(d, HES_DMA_COMMAND_CONTEXT);
	if (id == HES_RING_CONTROL_EVENT || id == HES_RING_DATA_EVENT)
		return mem(d, HES_DMA_EVENT_CONTEXTS) + (id == HES_RING_DATA_EVENT ? 44 : 0);
	return mem(d, HES_DMA_CHANNEL_CONTEXTS) + (id == HES_RING_TX ? 20 : 21) * 44;
}

static void event(struct device *d, enum hes_wcn_ring_id er, uint8_t type, uint8_t code,
                  uint8_t ch, uint64_t ptr, uint16_t bytes)
{
	const struct hes_wcn_ring *r = &d->layout.rings[er];
	assert(d->produced[er] != d->released[er]);
	uint8_t *p = d->arena + (size_t)(r->base - d->layout.base) + d->produced[er] * 16;
	memset(p, 0, 16);
	put64(p, ptr); put16(p + 8, bytes); p[11] = code; p[14] = type; p[15] = ch;
	d->produced[er] = (d->produced[er] + 1) % r->entries;
	put64(ctxt(d, er) + 28, r->base + d->produced[er] * 16);
}

/* Independent QRTR v1 fixtures: no production encoder builds device replies. */
static struct datagram packet(uint32_t type, uint32_t src_port, uint32_t dst_port,
                              size_t payload, bool confirm)
{
	struct datagram p = { .bytes = 32 + ((payload + 3) & ~(size_t)3) };
	assert(p.bytes <= sizeof(p.data));
	put32(p.data, 1); put32(p.data + 4, type); put32(p.data + 8, 7);
	put32(p.data + 12, src_port); put32(p.data + 16, confirm);
	put32(p.data + 20, (uint32_t)payload); put32(p.data + 24, 1);
	put32(p.data + 28, dst_port);
	return p;
}
static struct datagram qmi_datagram(uint8_t qtype, uint16_t id, uint16_t txn,
                                    const uint8_t *tlvs, size_t tlvlen,
                                    uint32_t src_node, uint32_t src_port,
                                    uint32_t dst_node, uint32_t dst_port)
{
	struct datagram p = {0};
	const size_t payload = 7 + tlvlen;
	const size_t padded = (payload + 3) & ~(size_t)3;
	p.bytes = 32 + padded;
	assert(payload <= UINT16_MAX && p.bytes <= sizeof(p.data));
	put32(p.data, 1); put32(p.data + 4, HES_QRTR_DATA);
	put32(p.data + 8, src_node); put32(p.data + 12, src_port);
	put32(p.data + 16, 1); put32(p.data + 20, (uint32_t)payload);
	put32(p.data + 24, dst_node); put32(p.data + 28, dst_port);
	uint8_t *q = p.data + 32;
	q[0] = qtype; put16(q + 1, txn); put16(q + 3, id); put16(q + 5, (uint16_t)tlvlen);
	if (tlvlen)
		memcpy(q + 7, tlvs, tlvlen);
	return p;
}
static struct datagram response_packet(uint16_t id, uint16_t txn, bool fail)
{
	uint8_t tlv[32];
	size_t n = 7;
	tlv[0] = 2; put16(tlv + 1, 4);
	put16(tlv + 3, fail ? 1 : 0); put16(tlv + 5, fail ? 42 : 0);
	if (!fail && id == HES_WLFW_CAP) {
		tlv[7] = 0x11; put16(tlv + 8, 4); put32(tlv + 10, 0x12345678U);
		n = 14;
	}
	return qmi_datagram(HES_QMI_RESPONSE, id, txn, tlv, n, 7, 0x4001, 1, 0x4000);
}
static struct datagram request_mem_ind(uint32_t src_node, uint32_t src_port)
{
	uint8_t tlv[64];
	uint8_t *v = tlv + 3;
	size_t at = 0;
	tlv[0] = 1;
	v[at++] = 2;
	for (unsigned i = 0; i < 2; ++i) {
		put32(v + at, test_mem_sizes[i]);
		put32(v + at + 4, (uint32_t)test_mem_types[i]);
		v[at + 8] = 0;
		at += 9;
	}
	put16(tlv + 1, (uint16_t)at);
	return qmi_datagram(HES_QMI_INDICATION, HES_WLFW_REQUEST_MEM, 0, tlv, 3 + at,
	                    src_node, src_port, 1, 0x4000);
}
static struct datagram empty_ind(uint16_t id)
{
	return qmi_datagram(HES_QMI_INDICATION, id, 0, NULL, 0, 7, 0x4001, 1, 0x4000);
}
static void enqueue(struct device *d, struct datagram p)
{
	assert(d->qwrite - d->qread < 8);
	unsigned format = d->wire_format;
	if (format == 3) format = d->qwrite % 3;
	if (format == 1) {
		/* Convert the independently built v1 fixture to a compact header.
		 * Use four opaque extension bytes; host TX remains v1. */
		struct datagram compact = {.bytes = p.bytes - 12};
		compact.data[0] = 3; compact.data[1] = (uint8_t)get32(p.data + 4);
		compact.data[2] = (uint8_t)get32(p.data + 16); compact.data[3] = 4;
		put32(compact.data + 4, get32(p.data + 20));
		put16(compact.data + 8, (uint16_t)get32(p.data + 8));
		put16(compact.data + 10, (uint16_t)get32(p.data + 12));
		put16(compact.data + 12, (uint16_t)get32(p.data + 24));
		put16(compact.data + 14, (uint16_t)get32(p.data + 28));
		memset(compact.data + 16, 0xa5, 4);
		memcpy(compact.data + 20, p.data + 32, p.bytes - 32);
		p = compact;
	} else if (format == 2 && get32(p.data + 28) == HES_QRTR_CTRL_PORT) {
		put32(p.data + 28, 0xffff);
	}
	d->queue[d->qwrite++ % 8] = p;
}
static struct datagram server(uint32_t type, uint32_t service)
{
	struct datagram p = packet(type, HES_QRTR_CTRL_PORT, HES_QRTR_CTRL_PORT, 20, false);
	put32(p.data + 32, type); put32(p.data + 36, service);
	put32(p.data + 40, 1); put32(p.data + 44, 7); put32(p.data + 48, 0x4001);
	return p;
}

struct tv { uint8_t tag; const uint8_t *v; size_t n; };
static int parse_tlvs(const uint8_t *src, size_t len, struct tv *out, unsigned cap)
{
	size_t at = 0;
	unsigned count = 0;
	while (at < len) {
		if (len - at < 3 || count == cap)
			return -1;
		const uint8_t tag = src[at];
		const size_t n = get16(src + at + 1);
		if (!tag || !n || n > len - at - 3)
			return -1;
		for (unsigned i = 0; i < count; ++i)
			if (out[i].tag == tag)
				return -1;
		out[count++] = (struct tv){ tag, src + at + 3, n };
		at += 3 + n;
	}
	return (int)count;
}
static const struct tv *find_tv(const struct tv *f, unsigned count, uint8_t tag)
{
	for (unsigned i = 0; i < count; ++i)
		if (f[i].tag == tag)
			return &f[i];
	return NULL;
}
static bool tag_u8(const struct tv *f, unsigned count, uint8_t tag, uint8_t value)
{
	const struct tv *t = find_tv(f, count, tag);
	return t && t->n == 1 && t->v[0] == value;
}
static bool tag_u32(const struct tv *f, unsigned count, uint8_t tag, uint32_t value)
{
	const struct tv *t = find_tv(f, count, tag);
	return t && t->n == 4 && get32(t->v) == value;
}
static uint16_t expected_id(const struct device *d, unsigned step)
{
	const unsigned segs = (unsigned)((d->client.bdf_size + HES_WLFW_BDF_BYTES - 1) /
	                                 HES_WLFW_BDF_BYTES);
	if (step == 0) return HES_WLFW_IND_REGISTER;
	if (step == 1) return d->expect_old_order ? HES_WLFW_CAP : HES_WLFW_HOST_CAP;
	if (step == 2) return HES_WLFW_RESPOND_MEM;
	if (step == 3) return HES_WLFW_CAP;
	if (step < 4 + segs) return HES_WLFW_BDF_DOWNLOAD;
	if (step == 4 + segs) return HES_WLFW_M3_INFO;
	if (step == 5 + segs) return HES_WLFW_WLAN_INI;
	if (step == 6 + segs) return HES_WLFW_WLAN_CFG;
	if (step == 7 + segs) return HES_WLFW_WLAN_MODE;
	return 0;
}
static bool valid_request(struct device *d, uint16_t id, const uint8_t *tlvs,
                          size_t tlvlen)
{
	struct tv f[16];
	const int n = parse_tlvs(tlvs, tlvlen, f, 16);
	if (n < 0)
		return false;
	const unsigned count = (unsigned)n;
	if (id == HES_WLFW_IND_REGISTER) {
		return count == 6 && tag_u8(f, count, 0x10, 1) &&
		       tag_u32(f, count, 0x15, HES_WLFW_CLIENT_ID) &&
		       tag_u8(f, count, 0x16, 1) && tag_u8(f, count, 0x17, 1) &&
		       tag_u8(f, count, 0x18, 1) && tag_u8(f, count, 0x1b, 1);
	}
	if (id == HES_WLFW_HOST_CAP) {
		return count == 6 && tag_u32(f, count, 0x10, 1) &&
		       tag_u8(f, count, 0x14, 1) && tag_u8(f, count, 0x16, 1) &&
		       tag_u8(f, count, 0x17, 1) && tag_u8(f, count, 0x1a, 0) &&
		       tag_u8(f, count, 0x1c, 0);
	}
	if (id == HES_WLFW_CAP)
		return count == 0;
	if (id == HES_WLFW_RESPOND_MEM) {
		const struct tv *t = find_tv(f, count, 1);
		if (count != 1 || !t || t->n != 1 + 2 * 17 || t->v[0] != 2)
			return false;
		for (unsigned i = 0; i < 2; ++i) {
			const uint8_t *s = t->v + 1 + i * 17;
			if (get64(s) != UINT64_C(0x9a000000) + (uint64_t)i * 0x10000U ||
			    get32(s + 8) != test_mem_sizes[i] ||
			    (int32_t)get32(s + 12) != test_mem_types[i] || s[16] != 0)
				return false;
		}
		return true;
	}
	if (id == HES_WLFW_BDF_DOWNLOAD) {
		const struct tv *data = find_tv(f, count, 0x13);
		const struct tv *seg = find_tv(f, count, 0x12);
		const struct tv *total = find_tv(f, count, 0x11);
		const struct tv *file = find_tv(f, count, 0x10);
		const struct tv *end = find_tv(f, count, 0x14);
		if (count != 7 || !data || !seg || !total || !file || !end ||
		    !tag_u8(f, count, 1, 1) || !tag_u8(f, count, 0x15, 0))
			return false;
		if (file->n != 4 || get32(file->v) != d->client.file_id ||
		    total->n != 4 || get32(total->v) != d->client.bdf_size ||
		    seg->n != 4 || get32(seg->v) != d->bdf_done || end->n != 1)
			return false;
		const size_t offset = (size_t)d->bdf_done * HES_WLFW_BDF_BYTES;
		const size_t chunk = d->client.bdf_size - offset < HES_WLFW_BDF_BYTES ?
		                     d->client.bdf_size - offset : HES_WLFW_BDF_BYTES;
		if (data->n != chunk + 2 || get16(data->v) != chunk ||
		    memcmp(data->v + 2, d->bdf + offset, chunk) != 0 ||
		    end->v[0] != (offset + chunk == d->client.bdf_size))
			return false;
		return true;
	}
	if (id == HES_WLFW_M3_INFO)
		return count == 2 &&
		       find_tv(f, count, 1) && find_tv(f, count, 1)->n == 8 &&
		       get64(find_tv(f, count, 1)->v) == d->client.m3_dma &&
		       find_tv(f, count, 2) && find_tv(f, count, 2)->n == 4 &&
		       get32(find_tv(f, count, 2)->v) == d->client.m3_size;
	if (id == HES_WLFW_WLAN_INI)
		return count == 1 && tag_u8(f, count, 0x10, 1);
	if (id == HES_WLFW_WLAN_CFG) {
		const struct tv *t = find_tv(f, count, 0x10);
		return count == 1 && t && t->n == 7 && !memcmp(t->v, "HES-W00", 7);
	}
	if (id == HES_WLFW_WLAN_MODE)
		return count == 1 && tag_u32(f, count, 1, 0);
	return false;
}

static void process_request(struct device *d, const uint8_t *request, size_t bytes)
{
	assert(bytes >= 40 && get32(request) == 1 && get32(request + 4) == HES_QRTR_DATA);
	assert(get32(request + 8) == 1 && get32(request + 12) == 0x4000);
	assert(get32(request + 24) == 7 && get32(request + 28) == 0x4001);
	const uint8_t *q = request + 32;
	assert(q[0] == 0 && get16(q + 1) && get16(q + 5) == get32(request + 20) - 7);
	const uint16_t txn = get16(q + 1), id = get16(q + 3);
	const size_t tlvlen = get16(q + 5);
	const uint8_t *tlvs = q + 7;
	++d->requests;
	if (d->fault == NO_REPLY || d->fault == DEL_SERVER) {
		if (d->fault == DEL_SERVER)
			enqueue(d, server(HES_QRTR_DEL_SERVER, HES_WLFW_SERVICE));
		return;
	}
	if (d->observed_count < sizeof(d->observed) / sizeof(d->observed[0]))
		d->observed[d->observed_count++] = id;
	const uint16_t expected = expected_id(d, d->step);
	if (id != expected) {
		d->order_refused = true;
		enqueue(d, response_packet(id, txn, true));
		return;
	}
	if (!valid_request(d, id, tlvs, tlvlen)) {
		d->wire_invalid = true;
		enqueue(d, response_packet(id, txn, true));
		return;
	}
	if (d->fault == BAD_TXN) {
		enqueue(d, response_packet(id, (uint16_t)(txn + 1), false));
		return;
	}
	if (d->fault == STALE_THEN_REPLY)
		enqueue(d, response_packet(id, (uint16_t)(txn + 1), false));
	const uint16_t wrong_txn = (uint16_t)(txn + 1);
	(void)wrong_txn;
	const bool neg = d->fail_req_id == id ||
	                 (d->fault == NEGATIVE_REPLY && d->step == 0);

	if (id == HES_WLFW_IND_REGISTER) {
		if (d->early_mask & EARLY_REQ_BEFORE_REG) {
			enqueue(d, request_mem_ind(7, 0x4001));
			d->req_mem_sent = true;
		}
		if (neg) {
			enqueue(d, response_packet(id, txn, true));
			return;
		}
		enqueue(d, response_packet(id, txn, false));
		++d->step;
		return;
	}
	if (id == HES_WLFW_HOST_CAP) {
		if ((d->early_mask & EARLY_REQ_BEFORE_HOST) && !d->req_mem_sent) {
			enqueue(d, request_mem_ind(7, 0x4001));
			d->req_mem_sent = true;
		}
		if (d->early_mask & EARLY_WRONG_PEER)
			enqueue(d, request_mem_ind(8, 0x4001));
		if (d->early_mask & EARLY_UNEXPECTED_FWMEM)
			enqueue(d, empty_ind(HES_WLFW_FW_MEM_READY));
		if (d->early_mask & EARLY_FLOOD) {
			for (unsigned i = 0; i < d->flood_count; ++i)
				enqueue(d, request_mem_ind(7, 0x4001));
			d->req_mem_sent = true;
		}
		if (d->early_mask & EARLY_DUPLICATE_REQ) {
			enqueue(d, request_mem_ind(7, 0x4001));
			enqueue(d, request_mem_ind(7, 0x4001));
			d->req_mem_sent = true;
		}
		if (neg) {
			enqueue(d, response_packet(id, txn, true));
			return;
		}
		enqueue(d, response_packet(id, txn, false));
		if (!d->req_mem_sent && !d->suppress_req_mem) {
			enqueue(d, request_mem_ind(7, 0x4001));
			d->req_mem_sent = true;
		}
		++d->step;
		return;
	}
	if (id == HES_WLFW_RESPOND_MEM) {
		if (d->early_mask & EARLY_FWMEM_BEFORE_RESP) {
			enqueue(d, empty_ind(HES_WLFW_FW_MEM_READY));
			d->fwmem_sent = true;
		}
		if (neg) {
			enqueue(d, response_packet(id, txn, true));
			return;
		}
		enqueue(d, response_packet(id, txn, false));
		if (!d->fwmem_sent && !d->suppress_fwmem) {
			enqueue(d, empty_ind(HES_WLFW_FW_MEM_READY));
			d->fwmem_sent = true;
		}
		++d->step;
		return;
	}
	if (id == HES_WLFW_CAP) {
		if (neg) {
			enqueue(d, response_packet(id, txn, true));
			return;
		}
		enqueue(d, response_packet(id, txn, false));
		++d->step;
		return;
	}
	if (id == HES_WLFW_BDF_DOWNLOAD) {
		if (neg) {
			enqueue(d, response_packet(id, txn, true));
			return;
		}
		enqueue(d, response_packet(id, txn, false));
		++d->bdf_done;
		++d->step;
		return;
	}
	if (id == HES_WLFW_M3_INFO) {
		if (d->early_mask & EARLY_FWREADY_BEFORE_M3) {
			enqueue(d, empty_ind(HES_WLFW_FW_READY));
			d->fwready_sent = true;
		}
		if (d->early_mask & EARLY_DUPLICATE_FWREADY) {
			enqueue(d, empty_ind(HES_WLFW_FW_READY));
			enqueue(d, empty_ind(HES_WLFW_FW_READY));
			d->fwready_sent = true;
		}
		if (neg) {
			enqueue(d, response_packet(id, txn, true));
			return;
		}
		enqueue(d, response_packet(id, txn, false));
		if (!d->fwready_sent && !d->suppress_fwready) {
			enqueue(d, empty_ind(HES_WLFW_FW_READY));
			d->fwready_sent = true;
		}
		++d->step;
		return;
	}
	if (neg) {
		enqueue(d, response_packet(id, txn, true));
		return;
	}
	enqueue(d, response_packet(id, txn, false));
	++d->step;
}

static bool doorbell(void *ctx, enum hes_wcn_ring_id id, uint64_t wp)
{
	struct device *d = ctx;
	if (++d->writes == d->fail_write) return false;
	const struct hes_wcn_ring *r = &d->layout.rings[id];
	assert(get64(ctxt(d, id) + 36) == wp);
	assert(wp >= r->base && wp < r->base + (uint64_t)r->entries * 16 && !(wp & 15));
	if (id == HES_RING_CONTROL_EVENT || id == HES_RING_DATA_EVENT) {
		d->released[id] = (d->released[id] + 1) % r->entries;
		assert(wp == r->base + d->released[id] * 16);
		return true;
	}
	uint64_t slot = r->base + d->consumed[id] * 16;
	const uint8_t *tre = d->arena + (size_t)(slot - d->layout.base);
	d->consumed[id] = (d->consumed[id] + 1) % r->entries;
	assert(wp == r->base + d->consumed[id] * 16);
	if (id == HES_RING_COMMAND) {
		assert(!get64(tre) && !get32(tre + 8) && tre[14] == 0x12);
		assert(tre[15] == 20 || tre[15] == 21);
		if (d->fault != NO_COMMAND)
			event(d, d->fault == COMMAND_WRONG_ER ? HES_RING_DATA_EVENT : HES_RING_CONTROL_EVENT,
			      0x21, d->fault == BAD_COMMAND ? 0x11 : 1, 0,
			      slot + (d->fault == COMMAND_BAD_PTR ? 16 : 0), 0);
	} else {
		assert(get32(tre + 12) == ((2U << 16) | (1U << 9)));
		uint64_t buffer = get64(tre); uint16_t bytes = get16(tre + 8);
		assert(buffer >= d->layout.base && buffer - d->layout.base <= d->layout.bytes - bytes);
		if (id == HES_RING_RX) {
			assert(!d->rx_posted && bytes == HES_WCN_IPCR_CAP);
			assert(buffer == d->layout.base + d->layout.region[HES_DMA_RX_BUFFER].offset);
			d->rx_posted = true; d->rx_dma = buffer; d->rx_slot = slot; d->rx_cap = bytes;
		} else {
			assert(id == HES_RING_TX);
			assert(buffer == d->layout.base + d->layout.region[HES_DMA_TX_BUFFER].offset ||
			       buffer == d->layout.base + d->layout.region[HES_DMA_CONTROL_BUFFER].offset);
			if (d->fault != NO_TX) event(d, HES_RING_DATA_EVENT, 0x22, 2, 20, slot,
			                            (uint16_t)(bytes - (d->fault == SHORT_TX ? 1 : 0)));
			const uint8_t *p = d->arena + (size_t)(buffer - d->layout.base);
			if (get32(p + 4) == HES_QRTR_HELLO) {
				assert(bytes == 52 && get32(p + 12) == HES_QRTR_CTRL_PORT &&
				       get32(p + 32) == HES_QRTR_HELLO);
				if (++d->hellos == 1 && d->fault != NO_SERVER) {
					struct datagram hello = packet(HES_QRTR_HELLO, HES_QRTR_CTRL_PORT,
					                                  HES_QRTR_CTRL_PORT, 20, false);
					put32(hello.data + 32, HES_QRTR_HELLO); enqueue(d, hello);
					enqueue(d, hello); /* never echo a peer's repeated HELLO indefinitely */
					enqueue(d, server(HES_QRTR_NEW_SERVER, 0x99));
					if (d->fault != WRONG_SERVER) enqueue(d, server(HES_QRTR_NEW_SERVER, HES_WLFW_SERVICE));
				}
			} else if (get32(p + 4) == HES_QRTR_RESUME_TX) {
				assert(bytes == 52 && get32(p + 12) == 0x4000 &&
				       ((get32(p + 24) == 7 && get32(p + 28) == 0x4001) ||
				        (get32(p + 24) == 8 && get32(p + 28) == 0x4001)) &&
				       get32(p + 32) == HES_QRTR_RESUME_TX &&
				       get32(p + 36) == 1 && get32(p + 40) == 0x4000);
				++d->resumes;
			} else process_request(d, p, bytes);
		}
	}
	return true;
}

static bool producer(void *ctx, enum hes_wcn_ring_id id, uint64_t *out)
{
	struct device *d = ctx;
	++d->polls;
	if (d->fault == PRODUCER_IO) return false;
	if (id == HES_RING_DATA_EVENT && d->rx_posted && d->qwrite != d->qread) {
		struct datagram p = d->queue[d->qread++ % 8];
		if (d->fault == BAD_PACKET) p.data[0] = 0xff;
		assert(p.bytes <= d->rx_cap);
		memcpy(d->arena + (size_t)(d->rx_dma - d->layout.base), p.data, p.bytes);
		event(d, id, 0x22, d->fault == RX_OVERFLOW ? 3 : 2, 21,
		      d->rx_slot + (d->fault == RX_BAD_PTR ? 16 : 0),
		      d->fault == RX_OVERSIZE ? (uint16_t)(d->rx_cap + 1) : (uint16_t)p.bytes);
		d->rx_posted = false;
	}
	*out = get64(ctxt(d, id) + 28);
	if (d->fault == BAD_PRODUCER) ++*out;
	return true;
}
static uint64_t now_ms(void *ctx)
{
	struct device *d = ctx;
	return d->fault == CLOCK_BACK && d->polls > 5 ? 999 : d->now;
}
static void sleep_ms(void *ctx, unsigned ms)
{
	struct device *d = ctx;
	if (d->fault != CLOCK_STOP) d->now += ms;
}
static void make_elf(uint8_t *elf)
{
	memset(elf, 0, 88); memcpy(elf, "\177ELF\1\1\1", 7); put32(elf + 20, 1);
	put32(elf + 28, 52); put16(elf + 40, 52); put16(elf + 42, 32); put16(elf + 44, 1);
	put32(elf + 52, 1); put32(elf + 56, 84); put32(elf + 68, 4); put32(elf + 72, 4);
}
static void setup(struct device *d, enum fault fault, size_t bdf_bytes)
{
	memset(d, 0, sizeof(*d)); d->fault = fault; d->now = 1000;
	assert(hes_wcn_dma_plan(88, 16, HES_WCN_IOVA_BASE + 4096, &d->layout));
	d->arena = aligned_alloc(4096, d->layout.bytes); d->bdf = malloc(bdf_bytes);
	assert(d->arena && d->bdf); memset(d->arena, 0x5a, d->layout.bytes);
	memset(d->bdf, 0xa5, bdf_bytes); make_elf(d->arena);
	const struct hes_wcn_fw_layout images = {
		.amss = {d->arena, 88, d->layout.base},
		.m3 = {mem(d, HES_DMA_M3), 16, d->layout.base + d->layout.region[HES_DMA_M3].offset},
		.vectors = mem(d, HES_DMA_VECTORS), .vector_cap = 4096,
		.vector_dma = d->layout.base + d->layout.region[HES_DMA_VECTORS].offset, .sequence = 1
	};
	assert(hes_wcn_fw_prepare(&images, &d->plan));
	assert(hes_wcn_fw_init(&d->rt, &d->plan, d->layout.rings));
	const struct hes_wcn_transport_io io = {d, doorbell, producer, now_ms, sleep_ms};
	assert(hes_wcn_transport_init(&d->transport, &d->rt, &d->layout, d->arena,
	                                d->layout.bytes, &io));
	assert(get32(ctxt(d, HES_RING_TX)) == 0x201 && get32(ctxt(d, HES_RING_TX) + 8) == 1);
	assert(get32(ctxt(d, HES_RING_RX) + 4) == 2);
	assert(get64(mem(d, HES_DMA_VECTORS)) == d->layout.base);
	assert(get64(mem(d, HES_DMA_VECTORS) + 8) == 88);
	d->released[HES_RING_CONTROL_EVENT] = 31; d->released[HES_RING_DATA_EVENT] = 255;
	d->mem_owner = (struct hes_wcn_qmi_mem_owner){ &d->owner, owner_grant, owner_release };
	d->client = (struct hes_wcn_qmi_config){
		.node = 1, .port = 0x4000, .bdf = d->bdf, .bdf_size = bdf_bytes,
		.file_id = 0x12345678U,
		.m3_dma = images.m3.dma, .m3_size = images.m3.size,
		.mem_owner = &d->mem_owner
	};
	assert(hes_wcn_fw_transition(&d->rt, 0x101));
	assert(hes_wcn_fw_transition(&d->rt, 0x200));
	if (fault != NO_EE && fault != CLOCK_STOP)
		event(d, HES_RING_CONTROL_EVENT, 0x40, fault == BAD_EE ? 3 : 2, 0, 0, 0);
}
static void cleanup(struct device *d) { free(d->arena); free(d->bdf); }
static size_t exchange(void *ctx, struct hes_wcn_runtime *rt, size_t bytes)
{
	struct device *d = ctx; assert(rt == &d->rt);
	return hes_wcn_transport_exchange(&d->transport, bytes);
}
static size_t receive_cb(void *ctx, struct hes_wcn_runtime *rt)
{
	struct device *d = ctx; assert(rt == &d->rt);
	return hes_wcn_transport_receive(&d->transport);
}
static bool handshake(struct device *d, size_t server_bytes)
{
	const struct hes_wcn_ipcr io = {d, mem(d, HES_DMA_TX_BUFFER), mem(d, HES_DMA_RX_BUFFER),
	                                  HES_WCN_IPCR_CAP, HES_WCN_IPCR_CAP,
	                                  exchange, receive_cb};
	return hes_wcn_fw_wlfw(&d->rt, &d->client, &io, server_bytes);
}
static unsigned request_count(const struct device *d)
{
	const unsigned segs = (unsigned)((d->client.bdf_size + HES_WLFW_BDF_BYTES - 1) /
	                                 HES_WLFW_BDF_BYTES);
	return 8 + segs;
}

static void test_reset_lifetime_guards(void)
{
	struct device d; setup(&d, NORMAL, 17);
	struct hes_wcn_runtime rt = {0};
	assert(hes_wcn_fw_init(&rt, &d.plan, d.layout.rings));
	struct test_owner owner = {0};
	const struct hes_wcn_qmi_mem_owner mo = { &owner, owner_grant, owner_release };
	rt.qmi.config.mem_owner = &mo;
	rt.qmi.mem_count = 1;
	rt.qmi.mem[0] = (struct hes_wcn_qmi_mem_grant){ UINT64_C(0x9a000000), 4096, 1 };
	rt.qmi.mem_size[0] = 4096;
	rt.qmi.mem_requested = true;
	rt.qmi.mem_acknowledged = true;
	rt.qmi.fw_mem_ready = true;
	rt.qmi.fw_ready = true;
	rt.qmi.phase = HES_WLFW_DONE;
	rt.qmi.txn = 5;
	const struct hes_wcn_runtime saved = rt;
	struct hes_wcn_transport out, before;
	memset(&out, 0xa5, sizeof(out));
	before = out;
	const struct hes_wcn_transport_io tio = { &d, doorbell, producer, now_ms, sleep_ms };
	assert(!hes_wcn_transport_init(&out, &rt, &d.layout, d.arena, d.layout.bytes, &tio));
	assert(!memcmp(&out, &before, sizeof(out)) && !memcmp(&rt, &saved, sizeof(rt)));
	assert(!hes_wcn_fw_init(&rt, &d.plan, d.layout.rings));
	assert(!memcmp(&rt, &saved, sizeof(rt)) && owner.releases == 0);
	assert(!hes_wcn_qmi_retire_memory(&rt.qmi, false));
	assert(!memcmp(&rt, &saved, sizeof(rt)) && owner.releases == 0);
	assert(hes_wcn_qmi_retire_memory(&rt.qmi, true) && owner.releases == 1);
	assert(hes_wcn_qmi_fresh(&rt.qmi) && rt.qmi.phase == HES_WLFW_UNINIT &&
	       !rt.qmi.fw_ready && !rt.qmi.fw_mem_ready && rt.qmi.mem_count == 0);
	assert(hes_wcn_fw_init(&rt, &d.plan, d.layout.rings));
	assert(hes_wcn_qmi_fresh(&rt.qmi) && rt.state == HES_MHI_BHI);
	cleanup(&d);
}

static void test_layout(void)
{
	struct hes_wcn_dma_layout l;
	const uint64_t base = HES_WCN_IOVA_BASE + 4096;
	assert(hes_wcn_dma_plan(88, 16, base, &l));
	assert(l.bytes % 4096 == 0 && l.region[HES_DMA_TX_BUFFER].bytes == 0x3c00);
	for (unsigned i = 1; i < HES_DMA_COUNT; ++i) {
		assert(!(l.region[i].offset & 4095));
		assert(l.region[i].offset >= l.region[i-1].offset + l.region[i-1].bytes);
	}
	struct hes_wcn_dma_layout saved = l;
	assert(!hes_wcn_dma_plan(SIZE_MAX, 16, base, &l));
	assert(!hes_wcn_dma_plan(16, SIZE_MAX, base, &l));
	assert(!hes_wcn_dma_plan(0, 16, base, &l));
	assert(!hes_wcn_dma_plan(16, 0, base, &l));
	assert(!hes_wcn_dma_plan(HES_WCN_POOL_SIZE, 16, base, &l));
	assert(!hes_wcn_dma_plan(16, 16, base - 4096, &l));
	assert(!hes_wcn_dma_plan(16, 16, base + 1, &l));
	assert(!hes_wcn_dma_plan(16, 16, HES_WCN_IPA_IOVA - 4096, &l));
	assert(!hes_wcn_dma_plan(16, 16, UINT64_MAX - 4095, &l));
	assert(!memcmp(&l, &saved, sizeof(l)));
	/* Last exact-fit pool boundary, then the first page which cannot fit. */
	size_t extra = l.bytes - 8192;
	assert(hes_wcn_dma_plan(HES_WCN_POOL_SIZE - extra - 4096, 16, base, &l));
	assert(l.bytes == HES_WCN_POOL_SIZE);
	assert(!hes_wcn_dma_plan(HES_WCN_POOL_SIZE - extra - 4096 + 1, 16, base, &l));
}

static void test_end_to_end(void)
{
	struct device d; setup(&d, NORMAL, HES_WLFW_BDF_BYTES * 140 + 17);
	size_t n = hes_wcn_transport_open(&d.transport, &d.client);
	assert(n == 52 && d.hellos == 2 && d.rt.mission && d.rt.tx_started && d.rt.rx_started);
	assert(handshake(&d, n));
	assert(d.requests == 149 && d.resumes == d.requests + 3);
	assert(!d.order_refused && !d.wire_invalid);
	assert(d.rt.qmi.phase == HES_WLFW_DONE && d.rt.qmi.acknowledged == d.client.bdf_size);
	assert(d.rt.qmi.fw_ready && d.rt.qmi.fw_mem_ready && d.rt.qmi.mem_acknowledged);
	assert(d.owner.calls == 2 && d.owner.granted == 2 && d.owner.releases == 0);
	/* Neither a second WLFW setup nor fw_init may wipe retained grants. */
	assert(!handshake(&d, n));
	assert(!hes_wcn_fw_init(&d.rt, &d.plan, d.layout.rings));
	assert(d.rt.state == HES_MHI_M0 && d.rt.qmi.phase == HES_WLFW_DONE &&
	       d.rt.qmi.mem_count == 2 && d.rt.qmi.fw_ready &&
	       d.owner.releases == 0);
	assert(!hes_wcn_qmi_retire_memory(&d.rt.qmi, false) && d.owner.releases == 0);
	assert(hes_wcn_qmi_retire_memory(&d.rt.qmi, true) && d.owner.releases == 2);
	assert(hes_wcn_qmi_fresh(&d.rt.qmi) && d.rt.qmi.phase == HES_WLFW_UNINIT &&
	       !d.rt.qmi.fw_ready && !d.rt.qmi.fw_mem_ready);
	assert(!d.transport.failed && d.rt.rings[HES_RING_TX].rp == d.rt.rings[HES_RING_TX].wp);
	assert(!d.rt.tx_bytes && !d.rt.rx_bytes);
	assert(get64(mem(&d, HES_DMA_VECTORS)) == d.layout.base && d.arena[84] == 0);
	assert(!hes_wcn_transport_open(&d.transport, &d.client));
	cleanup(&d);
}

static void test_wire_formats(void)
{
	for (unsigned format = 1; format <= 3; ++format) {
		struct device d; setup(&d, NORMAL, HES_WLFW_BDF_BYTES * 140 + 17);
		d.wire_format = format;
		size_t n = hes_wcn_transport_open(&d.transport, &d.client);
		assert(n && handshake(&d, n));
		assert(d.requests == 149 && d.resumes == d.requests + 3 && d.hellos == 2);
		assert(!d.order_refused && !d.wire_invalid);
		assert(!d.transport.failed && d.rt.qmi.phase == HES_WLFW_DONE &&
		       d.rt.qmi.acknowledged == d.client.bdf_size);
		assert(hes_wcn_qmi_retire_memory(&d.rt.qmi, true) && d.owner.releases == 2);
		cleanup(&d);
	}
	puts("WCN transport: compact, legacy and mixed RX handshakes passed (149 requests each)");
}

static void test_strict_wire_sequence(void)
{
	static const uint16_t expected[] = {
		HES_WLFW_IND_REGISTER, HES_WLFW_HOST_CAP, HES_WLFW_RESPOND_MEM,
		HES_WLFW_CAP, HES_WLFW_BDF_DOWNLOAD, HES_WLFW_M3_INFO,
		HES_WLFW_WLAN_INI, HES_WLFW_WLAN_CFG, HES_WLFW_WLAN_MODE
	};
	struct device d; setup(&d, NORMAL, 17);
	size_t n = hes_wcn_transport_open(&d.transport, &d.client);
	const bool okay = n && handshake(&d, n);
	if (!okay)
		fprintf(stderr, "strict seq fail n=%zu failed=%d order=%d wire=%d req=%u phase=%u err=%u qwait=%d qtxn=%u\n",
		        n, d.transport.failed, d.order_refused, d.wire_invalid, d.requests,
		        d.rt.qmi.phase, d.rt.qmi.error, d.rt.qmi.waiting, d.rt.qmi.txn);
	assert(okay);
	assert(!d.order_refused && !d.wire_invalid);
	assert(d.observed_count == sizeof(expected) / sizeof(expected[0]));
	for (unsigned i = 0; i < d.observed_count; ++i)
		assert(d.observed[i] == expected[i]);
	assert(d.rt.qmi.phase == HES_WLFW_DONE);
	assert(hes_wcn_qmi_retire_memory(&d.rt.qmi, true) && d.owner.releases == 2);
	cleanup(&d);

	/* A synthetic peer enforcing the old invented IND_REGISTER -> target CAP
	 * order refuses HOST_CAP and does not let the handshake complete. */
	setup(&d, NORMAL, 17);
	d.expect_old_order = true;
	n = hes_wcn_transport_open(&d.transport, &d.client);
	assert(n && !handshake(&d, n));
	assert(d.order_refused && d.requests == 2);
	assert(d.observed_count == 2 && d.observed[0] == HES_WLFW_IND_REGISTER &&
	       d.observed[1] == HES_WLFW_HOST_CAP);
	assert(d.rt.qmi.phase == HES_WLFW_FAILED && d.rt.qmi.error == 42);
	assert(d.owner.calls == 0 && d.owner.granted == 0 && d.owner.releases == 0);
	cleanup(&d);
	puts("WCN transport: strict independent peer accepted Linux startup order and refused old order");
}

static void check_early(unsigned mask, unsigned extra_resumes)
{
	struct device d; setup(&d, NORMAL, 17);
	d.early_mask = mask;
	size_t n = hes_wcn_transport_open(&d.transport, &d.client);
	assert(n == 52 && handshake(&d, n));
	assert(!d.order_refused && !d.wire_invalid);
	assert(d.requests == request_count(&d));
	assert(d.resumes == d.requests + 3 + extra_resumes);
	assert(d.rt.qmi.phase == HES_WLFW_DONE && d.rt.qmi.fw_ready &&
	       d.rt.qmi.fw_mem_ready && d.rt.qmi.mem_acknowledged &&
	       d.rt.qmi.acknowledged == d.client.bdf_size);
	assert(d.owner.calls == 2 && d.owner.granted == 2 && d.owner.releases == 0);
	assert(hes_wcn_qmi_retire_memory(&d.rt.qmi, true) && d.owner.releases == 2);
	cleanup(&d);
}

static void test_interleavings(void)
{
	check_early(EARLY_REQ_BEFORE_REG, 0);
	check_early(EARLY_REQ_BEFORE_HOST, 0);
	check_early(EARLY_FWMEM_BEFORE_RESP, 0);
	check_early(EARLY_FWREADY_BEFORE_M3, 0);
	check_early(EARLY_REQ_BEFORE_REG | EARLY_REQ_BEFORE_HOST |
	            EARLY_FWMEM_BEFORE_RESP | EARLY_FWREADY_BEFORE_M3, 0);
	check_early(EARLY_WRONG_PEER, 1);
	check_early(EARLY_DUPLICATE_FWREADY, 1);
	puts("WCN transport: REQUEST_MEM/HOST_CAP, FW_MEM_READY/RESPOND_MEM and FW_READY/M3 interleavings passed");
}

static void check_negative_pending(struct device *d, unsigned grants)
{
	assert(!d->order_refused && !d->wire_invalid);
	assert(d->rt.qmi.phase == HES_WLFW_FAILED && d->rt.qmi.error == 42);
	assert(d->owner.calls == grants && d->owner.granted == grants);
	assert(d->owner.releases == 0 && d->rt.qmi.mem_count == grants);
	if (grants) {
		assert(d->rt.qmi.mem_requested && !d->rt.qmi.fw_ready);
		if (d->fail_req_id == HES_WLFW_RESPOND_MEM)
			assert(!d->rt.qmi.fw_mem_ready);
	} else {
		assert(!d->rt.qmi.mem_requested && d->rt.qmi.mem_count == 0);
	}
	assert(!hes_wcn_qmi_retire_memory(&d->rt.qmi, false) && d->owner.releases == 0);
	assert(hes_wcn_qmi_retire_memory(&d->rt.qmi, true));
	assert(d->owner.releases == grants);
}

static void test_negative_with_pending(void)
{
	struct device d;
	setup(&d, NEGATIVE_REPLY, 17);
	d.early_mask = EARLY_REQ_BEFORE_REG;
	size_t n = hes_wcn_transport_open(&d.transport, &d.client);
	assert(n && !handshake(&d, n));
	check_negative_pending(&d, 0);
	cleanup(&d);

	setup(&d, NORMAL, 17);
	d.fail_req_id = HES_WLFW_HOST_CAP;
	d.early_mask = EARLY_REQ_BEFORE_HOST;
	n = hes_wcn_transport_open(&d.transport, &d.client);
	assert(n && !handshake(&d, n));
	check_negative_pending(&d, 0);
	cleanup(&d);

	setup(&d, NORMAL, 17);
	d.fail_req_id = HES_WLFW_RESPOND_MEM;
	d.early_mask = EARLY_FWMEM_BEFORE_RESP;
	n = hes_wcn_transport_open(&d.transport, &d.client);
	assert(n && !handshake(&d, n));
	assert(!d.rt.qmi.mem_acknowledged);
	check_negative_pending(&d, 2);
	cleanup(&d);

	setup(&d, NORMAL, 17);
	d.fail_req_id = HES_WLFW_M3_INFO;
	d.early_mask = EARLY_FWREADY_BEFORE_M3;
	n = hes_wcn_transport_open(&d.transport, &d.client);
	assert(n && !handshake(&d, n));
	assert(d.rt.qmi.acknowledged == d.client.bdf_size);
	check_negative_pending(&d, 2);
	cleanup(&d);
	puts("WCN transport: negative replies with pending early indications never apply them or release grants");
}

static void test_duplicate_and_invalid_traffic(void)
{
	struct device d; setup(&d, NORMAL, 17);
	d.early_mask = EARLY_UNEXPECTED_FWMEM;
	size_t n = hes_wcn_transport_open(&d.transport, &d.client);
	assert(n && !handshake(&d, n));
	assert(!d.order_refused && !d.wire_invalid);
	assert(d.owner.calls == 0 && d.owner.granted == 0 && d.owner.releases == 0);
	assert(d.rt.qmi.phase == HES_WLFW_WAIT_REQUEST_MEM && !d.rt.qmi.mem_requested);
	cleanup(&d);

	setup(&d, NORMAL, 17);
	d.early_mask = EARLY_DUPLICATE_REQ;
	n = hes_wcn_transport_open(&d.transport, &d.client);
	assert(n && !handshake(&d, n));
	assert(!d.order_refused && !d.wire_invalid);
	assert(d.owner.calls == 2 && d.owner.granted == 2 && d.owner.releases == 0);
	assert(d.rt.qmi.mem_count == 2 && d.rt.qmi.mem_acknowledged &&
	       !d.rt.qmi.fw_mem_ready);
	assert(hes_wcn_qmi_retire_memory(&d.rt.qmi, true) && d.owner.releases == 2);
	cleanup(&d);

	setup(&d, NORMAL, 17);
	d.early_mask = EARLY_FLOOD;
	d.flood_count = HES_WCN_IND_QUEUE + 1;
	n = hes_wcn_transport_open(&d.transport, &d.client);
	assert(n && !handshake(&d, n));
	assert(d.transport.failed && d.owner.calls == 0 && d.rt.qmi.mem_count == 0);
	cleanup(&d);
	puts("WCN transport: unexpected, duplicate and queue-overflow indications did not advance state");
}

static void test_owner_fail_closed(void)
{
	struct device d;
	setup(&d, NORMAL, 17);
	d.client.mem_owner = NULL;
	size_t n = hes_wcn_transport_open(&d.transport, &d.client);
	assert(n && !handshake(&d, n));
	assert(d.rt.qmi.phase == HES_WLFW_FAILED && d.rt.qmi.error == HES_WLFW_ERROR_LOCAL);
	assert(d.owner.calls == 0 && d.owner.granted == 0 && d.owner.releases == 0);
	assert(d.rt.qmi.mem_count == 0);
	cleanup(&d);

	setup(&d, NORMAL, 17);
	d.owner.mode = OWNER_REFUSE;
	n = hes_wcn_transport_open(&d.transport, &d.client);
	assert(n && !handshake(&d, n));
	assert(d.rt.qmi.phase == HES_WLFW_FAILED && d.rt.qmi.error == HES_WLFW_ERROR_LOCAL);
	assert(d.owner.calls == 1 && d.owner.granted == 0 && d.owner.releases == 0 &&
	       d.rt.qmi.mem_count == 0);
	cleanup(&d);

	setup(&d, NORMAL, 17);
	d.owner.mode = OWNER_PARTIAL;
	n = hes_wcn_transport_open(&d.transport, &d.client);
	assert(n && !handshake(&d, n));
	assert(d.rt.qmi.phase == HES_WLFW_FAILED && d.rt.qmi.error == HES_WLFW_ERROR_LOCAL);
	assert(d.owner.calls == 2 && d.owner.granted == 1 && d.owner.releases == 0);
	assert(d.rt.qmi.mem_count == 1);
	assert(!hes_wcn_qmi_retire_memory(&d.rt.qmi, false) && d.owner.releases == 0);
	assert(hes_wcn_qmi_retire_memory(&d.rt.qmi, true) && d.owner.releases == 1);
	cleanup(&d);

	setup(&d, NORMAL, 17);
	d.owner.mode = OWNER_BAD_ALIGN;
	n = hes_wcn_transport_open(&d.transport, &d.client);
	assert(n && !handshake(&d, n));
	assert(d.rt.qmi.phase == HES_WLFW_FAILED && d.rt.qmi.error == HES_WLFW_ERROR_LOCAL);
	assert(d.owner.calls == 1 && d.owner.granted == 1 && d.owner.releases == 0 &&
	       d.rt.qmi.mem_count == 1);
	assert(hes_wcn_qmi_retire_memory(&d.rt.qmi, true) && d.owner.releases == 1);
	cleanup(&d);
	puts("WCN transport: missing, refusing, partial and misaligned owner grants failed closed and retained");
}

static void test_timeout_retains_grants(void)
{
	struct device d; setup(&d, NORMAL, 17);
	d.suppress_req_mem = true;
	size_t n = hes_wcn_transport_open(&d.transport, &d.client);
	assert(n && !handshake(&d, n));
	assert(d.transport.failed && d.owner.calls == 0 && d.rt.qmi.mem_count == 0);
	cleanup(&d);

	setup(&d, NORMAL, 17);
	d.suppress_fwmem = true;
	n = hes_wcn_transport_open(&d.transport, &d.client);
	assert(n && !handshake(&d, n));
	assert(d.transport.failed);
	assert(d.rt.qmi.phase == HES_WLFW_WAIT_FW_MEM_READY);
	assert(d.rt.qmi.mem_count == 2 && d.rt.qmi.mem_requested &&
	       d.rt.qmi.mem_acknowledged && !d.rt.qmi.fw_mem_ready);
	assert(d.owner.calls == 2 && d.owner.granted == 2 && d.owner.releases == 0);
	assert(!hes_wcn_fw_init(&d.rt, &d.plan, d.layout.rings));
	assert(d.rt.qmi.mem_count == 2 && d.owner.releases == 0);
	assert(!hes_wcn_qmi_retire_memory(&d.rt.qmi, false) && d.owner.releases == 0);
	assert(hes_wcn_qmi_retire_memory(&d.rt.qmi, true) && d.owner.releases == 2);
	assert(hes_wcn_qmi_fresh(&d.rt.qmi) && !d.rt.qmi.fw_ready &&
	       !d.rt.qmi.fw_mem_ready && d.rt.qmi.phase == HES_WLFW_UNINIT);
	cleanup(&d);
	puts("WCN transport: request/indication timeouts failed closed and retained live DMA grants until retire");
}

static void rejected_event(struct device *d, enum hes_wcn_ring_id er, uint64_t producer_ptr,
                             const uint8_t *ev, size_t bytes)
{
	struct hes_wcn_runtime saved = d->rt;
	struct hes_wcn_completion out, before; memset(&out, 0xa5, sizeof(out)); before = out;
	assert(!hes_wcn_fw_event(&d->rt, er, producer_ptr, ev, bytes, &out));
	assert(!memcmp(&out, &before, sizeof(out)) && !memcmp(&d->rt, &saved, sizeof(saved)));
}
static uint64_t next_event_ptr(struct device *d, enum hes_wcn_ring_id er)
{
	const struct hes_wcn_ring *r = &d->rt.rings[er];
	return r->base + (uint64_t)((r->rp + 1) % r->entries) * 16;
}
static void test_completion_validation(void)
{
	struct device d; setup(&d, NORMAL, 17);
	uint8_t ev[16] = {0}, tre[16]; struct hes_wcn_post post;
	struct hes_wcn_completion out;
	assert(!hes_wcn_fw_start(&d.rt, 20, tre, sizeof(tre), &post));
	ev[14] = 0x40; ev[11] = 2;
	assert(hes_wcn_fw_event(&d.rt, HES_RING_CONTROL_EVENT,
	                         next_event_ptr(&d, HES_RING_CONTROL_EVENT), ev, 16, &out));
	assert(out.kind == HES_WCN_NOTIFY_EE && d.rt.mission);
	/* Recycle ER0 across several wraps. The available-slot doorbell always
	 * trails the next event to consume by one slot. */
	ev[14] = 0x20;
	for (unsigned i = 0; i < 100; ++i) {
		assert(hes_wcn_fw_event(&d.rt, HES_RING_CONTROL_EVENT,
		                         next_event_ptr(&d, HES_RING_CONTROL_EVENT), ev, 16, &out));
		const struct hes_wcn_ring *r = &d.rt.rings[HES_RING_CONTROL_EVENT];
		assert(r->wp == ((r->rp - 1) & 31) && out.recycle_db == r->base + r->wp * 16);
	}
	assert(!hes_wcn_fw_start(&d.rt, 22, tre, 16, &post));
	assert(!hes_wcn_fw_start(&d.rt, 20, tre, 15, &post));
	for (unsigned ch = 20; ch <= 21; ++ch) {
		assert(hes_wcn_fw_start(&d.rt, ch, tre, 16, &post));
		assert(!hes_wcn_fw_start(&d.rt, ch, tre, 16, &post));
		memset(ev, 0, sizeof(ev)); put64(ev, post.slot); ev[11] = 1; ev[14] = 0x21;
		rejected_event(&d, HES_RING_DATA_EVENT, next_event_ptr(&d, HES_RING_DATA_EVENT), ev, 16);
		put64(ev, post.slot + 16);
		rejected_event(&d, HES_RING_CONTROL_EVENT, next_event_ptr(&d, HES_RING_CONTROL_EVENT), ev, 16);
		put64(ev, post.slot); ev[11] = 0x11;
		rejected_event(&d, HES_RING_CONTROL_EVENT, next_event_ptr(&d, HES_RING_CONTROL_EVENT), ev, 16);
		ev[11] = 1;
		assert(hes_wcn_fw_event(&d.rt, HES_RING_CONTROL_EVENT,
		                         next_event_ptr(&d, HES_RING_CONTROL_EVENT), ev, 16, &out));
		assert(out.channel == ch && !d.rt.starting);
		assert(!hes_wcn_fw_start(&d.rt, ch, tre, 16, &post));
	}
	for (unsigned iteration = 0; iteration < 300; ++iteration) {
		for (unsigned ch = 20; ch <= 21; ++ch) {
			enum hes_wcn_ring_id id = ch == 20 ? HES_RING_TX : HES_RING_RX;
			uint64_t buffer = d.layout.base + d.layout.region[ch == 20 ? HES_DMA_TX_BUFFER : HES_DMA_RX_BUFFER].offset;
			assert(!hes_wcn_fw_transfer(&d.rt, ch, d.layout.rings[id].base, 128, tre, 16, &post));
			assert(hes_wcn_fw_transfer(&d.rt, ch, buffer, 128, tre, 16, &post));
			assert(!hes_wcn_fw_transfer(&d.rt, ch, buffer, 128, tre, 16, &post));
			memset(ev, 0, sizeof(ev)); put64(ev, post.slot);
			put16(ev + 8, 128); ev[11] = 2; ev[14] = 0x22; ev[15] = (uint8_t)ch;
			uint64_t producer_ptr = next_event_ptr(&d, HES_RING_DATA_EVENT);
			rejected_event(&d, HES_RING_DATA_EVENT, producer_ptr, ev, 15);
			rejected_event(&d, HES_RING_DATA_EVENT, producer_ptr + 1, ev, 16);
			rejected_event(&d, HES_RING_DATA_EVENT, d.layout.rings[HES_RING_DATA_EVENT].base + 4096, ev, 16);
			put16(ev + 8, 129); rejected_event(&d, HES_RING_DATA_EVENT, producer_ptr, ev, 16);
			put16(ev + 8, 0); rejected_event(&d, HES_RING_DATA_EVENT, producer_ptr, ev, 16);
			put16(ev + 8, 127);
			if (ch == 20) rejected_event(&d, HES_RING_DATA_EVENT, producer_ptr, ev, 16);
			put16(ev + 8, 128);
			assert(hes_wcn_fw_event(&d.rt, HES_RING_DATA_EVENT, producer_ptr, ev, 16, &out));
			assert(out.bytes == 128 && out.channel == ch && d.rt.rings[id].rp == d.rt.rings[id].wp);
			rejected_event(&d, HES_RING_DATA_EVENT, next_event_ptr(&d, HES_RING_DATA_EVENT), ev, 16);
		}
	}
	cleanup(&d);
}

static void test_init_validation(void)
{
	struct device d; setup(&d, NORMAL, 17);
	assert(hes_wcn_fw_init(&d.rt, &d.plan, d.layout.rings));
	const struct hes_wcn_transport_io io = {&d, doorbell, producer, now_ms, sleep_ms};
	struct hes_wcn_transport out, saved; memset(&out, 0xa5, sizeof(out)); saved = out;
	uint8_t *before = malloc(d.layout.bytes); assert(before); memcpy(before, d.arena, d.layout.bytes);
	for (unsigned i = 0; i < HES_DMA_COUNT; ++i) {
		struct hes_wcn_dma_layout bad = d.layout; ++bad.region[i].offset;
		assert(!hes_wcn_transport_init(&out, &d.rt, &bad, d.arena, d.layout.bytes, &io));
		bad = d.layout;
		/* Image lengths are planner inputs, so alter their page geometry. */
		bad.region[i].bytes += i <= HES_DMA_M3 ? 4096 : 1;
		assert(!hes_wcn_transport_init(&out, &d.rt, &bad, d.arena, d.layout.bytes, &io));
	}
	for (unsigned i = 0; i < HES_RING_COUNT; ++i) {
		struct hes_wcn_dma_layout bad = d.layout; ++bad.rings[i].base;
		assert(!hes_wcn_transport_init(&out, &d.rt, &bad, d.arena, d.layout.bytes, &io));
	}
	assert(!hes_wcn_transport_init(&out, &d.rt, &d.layout, d.arena + 1, d.layout.bytes, &io));
	assert(!hes_wcn_transport_init(&out, &d.rt, &d.layout, d.arena, d.layout.bytes - 1, &io));
	struct hes_wcn_transport_io missing = io; missing.producer = NULL;
	assert(!hes_wcn_transport_init(&out, &d.rt, &d.layout, d.arena, d.layout.bytes, &missing));
	assert(!memcmp(&out, &saved, sizeof(out)) && !memcmp(before, d.arena, d.layout.bytes));
	assert(!d.writes && !d.polls); free(before); cleanup(&d);
}

static void test_faults(void)
{
	unsigned tested = 0;
	for (enum fault fault = NO_EE; fault <= CLOCK_STOP; ++fault) {
		struct device d; setup(&d, fault, 17);
		size_t n = hes_wcn_transport_open(&d.transport, &d.client);
		if (fault == NO_REPLY || fault == BAD_TXN || fault == DEL_SERVER) {
			assert(n == 52); assert(!handshake(&d, n));
		} else assert(!n);
		assert(d.transport.failed);
		unsigned writes = d.writes;
		assert(!hes_wcn_transport_open(&d.transport, &d.client));
		assert(!hes_wcn_transport_exchange(&d.transport, 52) && d.writes == writes);
		assert(d.polls <= 2 * (HES_WCN_OPEN_TIMEOUT_MS + 2));
		if (fault == NO_EE) assert(!d.writes);
		cleanup(&d); ++tested;
	}
	for (unsigned i = 1; i <= 18; ++i) {
		struct device d; setup(&d, NORMAL, 17); d.fail_write = i;
		size_t n = hes_wcn_transport_open(&d.transport, &d.client);
		if (n) assert(!handshake(&d, n));
		assert(d.transport.failed && d.writes == i); cleanup(&d); ++tested;
	}
	struct device d; setup(&d, STALE_THEN_REPLY, 17);
	size_t n = hes_wcn_transport_open(&d.transport, &d.client);
	assert(n && handshake(&d, n));
	assert(!d.order_refused && !d.wire_invalid);
	assert(d.requests == 9 && d.resumes == 2 * d.requests + 3);
	assert(hes_wcn_qmi_retire_memory(&d.rt.qmi, true) && d.owner.releases == 2);
	cleanup(&d);
	setup(&d, NEGATIVE_REPLY, 17); n = hes_wcn_transport_open(&d.transport, &d.client);
	assert(n && !handshake(&d, n) && d.rt.qmi.phase == HES_WLFW_FAILED && d.rt.qmi.error == 42);
	cleanup(&d);
	printf("WCN transport: %u startup/I/O/clock fault cases plus stale and negative QMI passed\n", tested);
}

int main(void)
{
	test_layout(); test_init_validation(); test_completion_validation();
	test_reset_lifetime_guards(); test_strict_wire_sequence(); test_end_to_end();
	test_wire_formats(); test_interleavings(); test_negative_with_pending();
	test_duplicate_and_invalid_traffic(); test_owner_fail_closed();
	test_timeout_retains_grants(); test_faults();
	puts("WCN transport: production DMA, EE, START_CH, dual events, HELLO, RESUME_TX, WLFW ordering, asynchronous indications, ownership and wraparound passed");
	return 0;
}
