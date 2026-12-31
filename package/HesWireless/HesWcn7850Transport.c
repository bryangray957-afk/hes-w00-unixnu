/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#include "HesWcn7850Transport.h"
#include "HesWcn7850Hw.h"
#include "HesWcn7850Wire.h"

#include <string.h>

static const uint32_t ring_counts[HES_RING_COUNT] = {
	HES_MHI_COMMAND_ENTRIES, HES_MHI_CONTROL_ENTRIES, HES_MHI_DATA_ENTRIES,
	HES_MHI_IPCR_ENTRIES, HES_MHI_IPCR_ENTRIES
};

bool
hes_wcn_dma_plan(size_t amss, size_t m3, uint64_t base, struct hes_wcn_dma_layout *out)
{
	if (!out || !amss || !m3 || amss > HES_WCN_POOL_SIZE || m3 > HES_WCN_POOL_SIZE ||
	    (base & 4095U) || base < HES_WCN_IOVA_BASE + HES_WCN_MSI_SIZE)
		return false;
	struct hes_wcn_dma_layout l = { .base = base };
	uint32_t sizes[HES_DMA_COUNT] = {
		(uint32_t)amss, (uint32_t)m3, 4096, HES_WCN_MAX_CHANNELS * HES_WCN_CONTEXT_BYTES,
		2 * HES_WCN_CONTEXT_BYTES, HES_WCN_CONTEXT_BYTES,
		HES_MHI_COMMAND_ENTRIES * 16, HES_MHI_CONTROL_ENTRIES * 16,
		HES_MHI_DATA_ENTRIES * 16, HES_MHI_IPCR_ENTRIES * 16, HES_MHI_IPCR_ENTRIES * 16,
		HES_WCN_IPCR_CAP, HES_WCN_IPCR_CAP, 64
	};
	for (unsigned i = 0; i < HES_DMA_COUNT; ++i) {
		uint32_t rounded = (sizes[i] + 4095U) & ~4095U;
		if (rounded > HES_WCN_POOL_SIZE - l.bytes)
			return false;
		l.region[i] = (struct hes_wcn_dma_slice){l.bytes, sizes[i]};
		l.bytes += rounded;
	}
	if (!hes_wcn_iova_span(base, l.bytes))
		return false;
	for (unsigned i = 0; i < HES_RING_COUNT; ++i)
		l.rings[i] = (struct hes_wcn_ring){base + l.region[HES_DMA_COMMAND_RING + i].offset,
		                                        ring_counts[i], 0, 0};
	*out = l;
	return true;
}

static uint8_t *
region(struct hes_wcn_transport *t, enum hes_wcn_dma_region id)
{
	return t->arena + t->layout.region[id].offset;
}

static uint64_t
dma(const struct hes_wcn_transport *t, enum hes_wcn_dma_region id)
{
	return t->layout.base + t->layout.region[id].offset;
}

static uint8_t *
context(struct hes_wcn_transport *t, enum hes_wcn_ring_id id)
{
	if (id == HES_RING_COMMAND)
		return region(t, HES_DMA_COMMAND_CONTEXT);
	if (id == HES_RING_CONTROL_EVENT || id == HES_RING_DATA_EVENT)
		return region(t, HES_DMA_EVENT_CONTEXTS) +
		       (id == HES_RING_DATA_EVENT ? HES_WCN_CONTEXT_BYTES : 0);
	return region(t, HES_DMA_CHANNEL_CONTEXTS) + HES_WCN_CONTEXT_BYTES *
	       (id == HES_RING_TX ? HES_MHI_IPCR_TX : HES_MHI_IPCR_RX);
}

static void
ring_context(uint8_t *p, const struct hes_wcn_ring *r)
{
	put64(p + 12, r->base);
	put64(p + 20, (uint64_t)r->entries * HES_MHI_TRE_BYTES);
	put64(p + 28, r->base);
	put64(p + 36, r->base + (uint64_t)r->wp * HES_MHI_TRE_BYTES);
}

bool
hes_wcn_transport_init(struct hes_wcn_transport *out, struct hes_wcn_runtime *rt,
                        const struct hes_wcn_dma_layout *l, uint8_t *arena,
                        size_t cap, const struct hes_wcn_transport_io *io)
{
	struct hes_wcn_dma_layout expected;
	if (!out || !rt || !l || !arena || ((uintptr_t)arena & 4095U) || !io ||
	    !io->doorbell || !io->producer || !io->now_ms || !io->sleep_ms ||
	    rt->state != HES_MHI_BHI || rt->mission || rt->starting || rt->tx_started ||
	    rt->rx_started || rt->tx_bytes || rt->rx_bytes ||
	    !hes_wcn_dma_plan(l->region[HES_DMA_AMSS].bytes, l->region[HES_DMA_M3].bytes,
	                       l->base, &expected) || l->bytes != expected.bytes || cap < l->bytes)
		return false;
	for (unsigned i = 0; i < HES_DMA_COUNT; ++i)
		if (l->region[i].offset != expected.region[i].offset ||
		    l->region[i].bytes != expected.region[i].bytes)
			return false;
	for (unsigned i = 0; i < HES_RING_COUNT; ++i) {
		const struct hes_wcn_ring *r = &rt->rings[i], *s = &l->rings[i];
		uint32_t wp = (i == HES_RING_CONTROL_EVENT || i == HES_RING_DATA_EVENT) ?
		              ring_counts[i] - 1 : 0;
		if (r->base != expected.rings[i].base || r->entries != ring_counts[i] ||
		    r->rp || r->wp != wp || s->base != r->base || s->entries != r->entries ||
		    s->rp || s->wp)
			return false;
	}
	struct hes_wcn_transport t = { .rt = rt, .layout = *l, .io = *io, .arena = arena };
	uint32_t first = l->region[HES_DMA_CHANNEL_CONTEXTS].offset;
	memset(arena + first, 0, l->bytes - first);
	/* All channel/ring preconditions were checked above. */
	(void)hes_wcn_mhi_channel(context(&t, HES_RING_TX), HES_WCN_CONTEXT_BYTES,
	                          HES_MHI_IPCR_TX, &l->rings[HES_RING_TX]);
	(void)hes_wcn_mhi_channel(context(&t, HES_RING_RX), HES_WCN_CONTEXT_BYTES,
	                          HES_MHI_IPCR_RX, &l->rings[HES_RING_RX]);
	ring_context(context(&t, HES_RING_COMMAND), &rt->rings[HES_RING_COMMAND]);
	for (unsigned i = HES_RING_CONTROL_EVENT; i <= HES_RING_DATA_EVENT; ++i) {
		uint8_t *p = context(&t, (enum hes_wcn_ring_id)i);
		put32(p, i == HES_RING_DATA_EVENT ? 1U << 16 : 0);
		put32(p + 4, 1);
		put32(p + 8, i == HES_RING_CONTROL_EVENT ? 1 : 2);
		ring_context(p, &rt->rings[i]);
	}
	*out = t;
	return true;
}

static bool
publish(struct hes_wcn_transport *t, enum hes_wcn_ring_id id, uint64_t wp)
{
	put64(context(t, id) + 36, wp);
	if (t->io.doorbell(t->io.ctx, id, wp))
		return true;
	t->failed = true;
	return false;
}

struct wait_budget { uint64_t start, last; uint32_t calls, limit; };

static struct wait_budget
budget(struct hes_wcn_transport *t, uint32_t ms)
{
	uint64_t now = t->io.now_ms(t->io.ctx);
	return (struct wait_budget){now, now, 0, ms};
}

/* A fixed call limit also bounds a broken/stopped clock and event floods. */
static bool
pump(struct hes_wcn_transport *t, struct wait_budget *b)
{
	uint64_t now = t->io.now_ms(t->io.ctx);
	if (t->failed || now < b->last || now - b->start >= b->limit || b->calls++ > b->limit) {
		t->failed = true;
		return false;
	}
	b->last = now;
	bool progress = false;
	for (unsigned i = HES_RING_CONTROL_EVENT; i <= HES_RING_DATA_EVENT; ++i) {
		enum hes_wcn_ring_id id = (enum hes_wcn_ring_id)i;
		const struct hes_wcn_ring *r = &t->rt->rings[id];
		uint64_t producer = 0;
		if (!t->io.producer(t->io.ctx, id, &producer))
			goto fail;
		if (producer == r->base + (uint64_t)r->rp * HES_MHI_TRE_BYTES)
			continue;
		uint8_t ev[HES_MHI_TRE_BYTES];
		memcpy(ev, region(t, (enum hes_wcn_dma_region)(HES_DMA_COMMAND_RING + i)) +
		           (size_t)r->rp * HES_MHI_TRE_BYTES, sizeof(ev));
		struct hes_wcn_completion done;
		if (!hes_wcn_fw_event(t->rt, id, producer, ev, sizeof(ev), &done))
			goto fail;
		if (done.kind == HES_WCN_COMPLETE_RX) {
			if (t->rx_ready || done.bytes > HES_WCN_IPCR_CAP)
				goto fail;
			t->rx_ready = true;
			t->rx_bytes = done.bytes;
		}
		if (!publish(t, id, done.recycle_db))
			return false;
		progress = true;
	}
	if (!progress)
		t->io.sleep_ms(t->io.ctx, 1);
	return true;
fail:
	t->failed = true;
	return false;
}

static uint8_t *
next_tre(struct hes_wcn_transport *t, enum hes_wcn_ring_id id)
{
	return region(t, (enum hes_wcn_dma_region)(HES_DMA_COMMAND_RING + id)) +
	       (size_t)t->rt->rings[id].wp * HES_MHI_TRE_BYTES;
}

static bool
start_channel(struct hes_wcn_transport *t, uint32_t ch, struct wait_budget *b)
{
	struct hes_wcn_post post;
	if (!hes_wcn_fw_start(t->rt, ch, next_tre(t, HES_RING_COMMAND), HES_MHI_TRE_BYTES, &post) ||
	    !publish(t, HES_RING_COMMAND, post.doorbell))
		return false;
	while (t->rt->starting)
		if (!pump(t, b))
			return false;
	return true;
}

static bool
post_rx(struct hes_wcn_transport *t)
{
	struct hes_wcn_post post;
	return !t->rx_ready && hes_wcn_fw_transfer(t->rt, HES_MHI_IPCR_RX,
	           dma(t, HES_DMA_RX_BUFFER), HES_WCN_IPCR_CAP, next_tre(t, HES_RING_RX),
	           HES_MHI_TRE_BYTES, &post) && publish(t, HES_RING_RX, post.doorbell);
}

static bool
send_sync(struct hes_wcn_transport *t, enum hes_wcn_dma_region buffer, size_t bytes,
            struct wait_budget *b)
{
	struct hes_wcn_post post;
	if (!bytes || bytes > t->layout.region[buffer].bytes ||
	    !hes_wcn_fw_transfer(t->rt, HES_MHI_IPCR_TX, dma(t, buffer), bytes,
	                           next_tre(t, HES_RING_TX), HES_MHI_TRE_BYTES, &post) ||
	    !publish(t, HES_RING_TX, post.doorbell))
		return false;
	while (t->rt->tx_bytes)
		if (!pump(t, b))
			return false;
	return true;
}

static bool
control(struct hes_wcn_transport *t, uint32_t type, uint32_t node, uint32_t port,
          uint32_t local_port, struct wait_budget *b)
{
	uint8_t payload[20] = {0};
	put32(payload, type);
	if (type == HES_QRTR_RESUME_TX) {
		put32(payload + 4, t->client.node);
		put32(payload + 8, local_port);
	}
	const struct hes_wcn_qrtr pkt = {
		.type = type, .src_node = t->client.node, .src_port = local_port,
		.dst_node = node, .dst_port = port, .payload = payload, .len = sizeof(payload)
	};
	size_t n = hes_wcn_qrtr_encode(region(t, HES_DMA_CONTROL_BUFFER),
	                                t->layout.region[HES_DMA_CONTROL_BUFFER].bytes, &pkt);
	return n && send_sync(t, HES_DMA_CONTROL_BUFFER, n, b);
}

static size_t
receive(struct hes_wcn_transport *t, bool discovery, struct wait_budget *b)
{
	for (;;) {
		while (!t->rx_ready)
			if (!pump(t, b))
				return 0;
		struct hes_wcn_qrtr p;
		const uint8_t *rx = region(t, HES_DMA_RX_BUFFER);
		if (!hes_wcn_qrtr_decode(rx, t->rx_bytes, &p))
			return 0;
		bool local = p.dst_node == t->client.node;
		bool to_ctrl = p.dst_port == HES_QRTR_CTRL_PORT &&
		               (local || p.dst_node == UINT32_MAX);
		bool to_data = local && p.dst_port == t->client.port;
		if (p.type == HES_QRTR_DATA && to_data && p.confirm_rx &&
		    !control(t, HES_QRTR_RESUME_TX, p.src_node, p.src_port, t->client.port, b))
			return 0;
		if (p.type == HES_QRTR_HELLO && to_ctrl && p.src_port == HES_QRTR_CTRL_PORT &&
		    p.len == 20 && get32(p.payload) == HES_QRTR_HELLO && !t->hello_replied) {
			t->hello_replied = true;
			if (!control(t, HES_QRTR_HELLO, p.src_node, HES_QRTR_CTRL_PORT, HES_QRTR_CTRL_PORT, b))
				return 0;
		}
		if (discovery && to_ctrl && p.type == HES_QRTR_NEW_SERVER) {
			struct hes_wcn_qmi found;
			if (hes_wcn_qmi_init(&found, &t->client, rx, t->rx_bytes, 1))
				return t->rx_bytes;
		} else if (!discovery && to_data && p.type == HES_QRTR_DATA) {
			struct hes_wcn_qmi_msg reply;
			const struct hes_wcn_qmi *q = &t->rt->qmi;
			if (hes_wcn_qmi_decode(rx, t->rx_bytes, &reply) &&
			    reply.type == HES_QMI_RESPONSE && reply.txn == q->txn && reply.id == q->phase &&
			    p.src_node == q->peer_node && p.src_port == q->peer_port)
				return t->rx_bytes;
		}
		if (!discovery && to_ctrl && p.src_node == t->rt->qmi.peer_node &&
		    p.src_port == HES_QRTR_CTRL_PORT && p.len == 20 && get32(p.payload) == p.type &&
		    (p.type == HES_QRTR_BYE ||
		     (p.type == HES_QRTR_DEL_SERVER && get32(p.payload + 4) == HES_WLFW_SERVICE &&
		      get32(p.payload + 8) == ((t->client.instance << 8) | 1U) &&
		      get32(p.payload + 12) == t->rt->qmi.peer_node &&
		      get32(p.payload + 16) == t->rt->qmi.peer_port)))
			return 0;
		t->rx_ready = false;
		t->rx_bytes = 0;
		if (!post_rx(t) || !pump(t, b))
			return 0;
	}
}

size_t
hes_wcn_transport_open(struct hes_wcn_transport *t, const struct hes_wcn_qmi_config *c)
{
	if (!t || t->failed || !t->rt || !c || t->opened || t->rt->state != HES_MHI_M0 ||
	    t->rt->starting || t->rt->tx_started || t->rt->rx_started ||
	    c->node == UINT32_MAX || !c->port || c->port >= HES_QRTR_CTRL_PORT ||
	    c->instance > 0xffffffU)
		return 0;
	t->client = *c;
	struct wait_budget b = budget(t, HES_WCN_OPEN_TIMEOUT_MS);
	while (!t->rt->mission)
		if (!pump(t, &b))
			return 0;
	if (!start_channel(t, HES_MHI_IPCR_TX, &b) ||
	    !start_channel(t, HES_MHI_IPCR_RX, &b) || !post_rx(t) ||
	    !control(t, HES_QRTR_HELLO, UINT32_MAX, HES_QRTR_CTRL_PORT, HES_QRTR_CTRL_PORT, &b))
		goto fail;
	size_t n = receive(t, true, &b);
	if (!n)
		goto fail;
	t->opened = true;
	return n;
fail:
	t->failed = true;
	return 0;
}

size_t
hes_wcn_transport_exchange(struct hes_wcn_transport *t, size_t bytes)
{
	if (!t || t->failed || !t->rt || !t->opened || !bytes || bytes > HES_WCN_IPCR_CAP ||
	    !t->rt->qmi.waiting)
		return 0;
	struct wait_budget b = budget(t, HES_WCN_EXCHANGE_TIMEOUT_MS);
	t->rx_ready = false;
	t->rx_bytes = 0;
	if (!post_rx(t) || !send_sync(t, HES_DMA_TX_BUFFER, bytes, &b))
		goto fail;
	size_t n = receive(t, false, &b);
	if (n)
		return n;
fail:
	t->failed = true;
	return 0;
}
