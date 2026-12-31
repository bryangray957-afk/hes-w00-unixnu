/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#include "HesWcn7850Transport.h"
#include "HesWcn7850Hw.h"
#include "HesWcn7850Wire.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Device model consumes the published DMA contexts/TREs and writes wire
 * completions, not host runtime indices. All startup, completion, polling
 * and WLFW state-machine functions below are the production C functions.
 * These tests cannot establish ownership, cache coherence or real RF I/O. */
enum fault {
	NORMAL, NO_EE, BAD_EE, NO_COMMAND, BAD_COMMAND, COMMAND_WRONG_ER, COMMAND_BAD_PTR,
	BAD_PRODUCER, PRODUCER_IO, NO_TX, SHORT_TX, RX_OVERFLOW, RX_OVERSIZE, RX_BAD_PTR,
	BAD_PACKET, NO_SERVER, WRONG_SERVER, NO_REPLY, BAD_TXN, DEL_SERVER,
	CLOCK_BACK, CLOCK_STOP, STALE_THEN_REPLY, NEGATIVE_REPLY
};
struct datagram { uint8_t data[128]; size_t bytes; };
struct device {
	struct hes_wcn_dma_layout layout;
	struct hes_wcn_runtime rt;
	struct hes_wcn_transport transport;
	struct hes_wcn_fw_plan plan;
	struct hes_wcn_qmi_config client;
	uint8_t *arena, *bdf;
	uint32_t produced[HES_RING_COUNT], released[HES_RING_COUNT], consumed[HES_RING_COUNT];
	struct datagram queue[8];
	unsigned qread, qwrite, polls, writes, fail_write, requests, resumes, hellos;
	uint64_t now, rx_slot, rx_dma;
	uint16_t rx_cap;
	bool rx_posted;
	unsigned wire_format; /* 0: v1, 1: compact, 2: legacy destination, 3: mixed */
	enum fault fault;
};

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
static void reply(struct device *d, const uint8_t *request, size_t bytes)
{
	assert(bytes >= 40 && get32(request) == 1 && get32(request + 4) == HES_QRTR_DATA);
	assert(get32(request + 8) == 1 && get32(request + 12) == 0x4000);
	assert(get32(request + 24) == 7 && get32(request + 28) == 0x4001);
	const uint8_t *q = request + 32;
	assert(q[0] == 0 && get16(q + 1) && get16(q + 5) == get32(request + 20) - 7);
	++d->requests;
	if (d->fault == NO_REPLY || d->fault == DEL_SERVER) {
		if (d->fault == DEL_SERVER) enqueue(d, server(HES_QRTR_DEL_SERVER, HES_WLFW_SERVICE));
		return;
	}
	struct datagram p = packet(HES_QRTR_DATA, 0x4001, 0x4000, 14, true);
	p.data[32] = 2; put16(p.data + 33, get16(q + 1));
	put16(p.data + 35, get16(q + 3)); put16(p.data + 37, 7);
	p.data[39] = 2; put16(p.data + 40, 4);
	if (d->fault == NEGATIVE_REPLY) { put16(p.data + 42, 1); put16(p.data + 44, 42); }
	if (d->fault == BAD_TXN || d->fault == STALE_THEN_REPLY) {
		struct datagram stale = p; put16(stale.data + 33, (uint16_t)(get16(q + 1) + 1));
		enqueue(d, stale);
		if (d->fault == BAD_TXN) return;
	}
	/* A real indication can arrive before a matching response. Drain and
	 * acknowledge it without advancing the pending QMI transaction. */
	struct datagram indication = packet(HES_QRTR_DATA, 0x4001, 0x4000, 7, true);
	indication.data[32] = 4; put16(indication.data + 35, 0x21);
	enqueue(d, indication);
	enqueue(d, p);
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
				assert(bytes == 52 && get32(p + 12) == 0x4000 && get32(p + 24) == 7 &&
				       get32(p + 28) == 0x4001 && get32(p + 32) == HES_QRTR_RESUME_TX &&
				       get32(p + 36) == 1 && get32(p + 40) == 0x4000);
				++d->resumes;
			} else reply(d, p, bytes);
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
	d->client = (struct hes_wcn_qmi_config){
		.node = 1, .port = 0x4000, .bdf = d->bdf, .bdf_size = bdf_bytes,
		.m3_dma = images.m3.dma, .m3_size = images.m3.size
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
static bool handshake(struct device *d, size_t server_bytes)
{
	const struct hes_wcn_ipcr io = {d, mem(d, HES_DMA_TX_BUFFER), mem(d, HES_DMA_RX_BUFFER),
	                                  HES_WCN_IPCR_CAP, HES_WCN_IPCR_CAP, exchange};
	return hes_wcn_fw_wlfw(&d->rt, &d->client, &io, server_bytes);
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
	assert(d.requests == 146 && d.resumes == 2 * d.requests);
	assert(d.rt.qmi.phase == HES_WLFW_DONE && d.rt.qmi.acknowledged == d.client.bdf_size);
	assert(!d.transport.failed && d.rt.rings[HES_RING_TX].rp == d.rt.rings[HES_RING_TX].wp);
	assert(!d.rt.tx_bytes && !d.rt.rx_bytes);
	assert(d.consumed[HES_RING_TX] == (2 + 3 * d.requests) % 64);
	assert(d.rt.rings[HES_RING_DATA_EVENT].rp == (2 + 5 * d.requests + 4) % 256);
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
		assert(d.requests == 146 && d.resumes == 2 * d.requests && d.hellos == 2);
		assert(!d.transport.failed && d.rt.qmi.phase == HES_WLFW_DONE &&
		       d.rt.qmi.acknowledged == d.client.bdf_size);
		cleanup(&d);
	}
	puts("WCN transport: compact, legacy and mixed RX handshakes passed (146 requests each)");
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
	assert(n && handshake(&d, n) && d.resumes == 3 * d.requests); cleanup(&d);
	setup(&d, NEGATIVE_REPLY, 17); n = hes_wcn_transport_open(&d.transport, &d.client);
	assert(n && !handshake(&d, n) && d.rt.qmi.phase == HES_WLFW_FAILED && d.rt.qmi.error == 42);
	cleanup(&d);
	printf("WCN transport: %u startup/I/O/clock fault cases plus stale and negative QMI passed\n", tested);
}

int main(void)
{
	test_layout(); test_init_validation(); test_completion_validation(); test_end_to_end();
	test_wire_formats(); test_faults();
	puts("WCN transport: production DMA, EE, START_CH, dual events, HELLO, RESUME_TX, WLFW and wraparound passed");
	return 0;
}
