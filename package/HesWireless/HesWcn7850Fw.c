/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#include "HesWcn7850Fw.h"
#include "HesWcn7850Hw.h"
#include "HesWcn7850Wire.h"

#include <string.h>

bool
hes_wcn_fw_validate(const uint8_t *src, size_t len)
{
	if (!src || len < 52 || len > HES_WCN_POOL_SIZE ||
	    src[0] != 0x7f || src[1] != 'E' || src[2] != 'L' || src[3] != 'F' ||
	    (src[4] != 1 && src[4] != 2) || src[5] != 1 || src[6] != 1 ||
	    get32(src + 20) != 1)
		return false;
	const bool wide = src[4] == 2;
	const unsigned header = wide ? 64 : 52, stride = wide ? 56 : 32;
	if (len < header || get16(src + (wide ? 52 : 40)) != header ||
	    get16(src + (wide ? 54 : 42)) != stride)
		return false;
	uint64_t table = wide ? get64(src + 32) : get32(src + 28);
	unsigned count = get16(src + (wide ? 56 : 44));
	if (table < header || table > len || !count || count == UINT16_MAX ||
	    count > (len - table) / stride)
		return false;

	bool load = false;
	for (unsigned i = 0; i < count; ++i) {
		const uint8_t *ph = src + table + i * stride;
		uint64_t offset = wide ? get64(ph + 8) : get32(ph + 4);
		uint64_t bytes = wide ? get64(ph + 32) : get32(ph + 16);
		if (bytes && (offset > len || bytes > len - offset))
			return false;
		if (get32(ph) == 1 && bytes) { /* PT_LOAD */
			uint64_t memory = wide ? get64(ph + 40) : get32(ph + 20);
			if (bytes > memory)
				return false;
			load = true;
		}
	}
	return load;
}

/* All callers first restrict both intervals to the WCN DMA aperture. */
static bool
overlap(uint64_t a, uint64_t n, uint64_t b, uint64_t m)
{
	return a < b + m && b < a + n;
}

static bool
image_ok(const struct hes_wcn_image *im)
{
	return im->data && im->size <= HES_WCN_POOL_SIZE && !(im->dma & 0xfffU) &&
	       hes_wcn_iova_span(im->dma, im->size);
}

bool
hes_wcn_fw_prepare(const struct hes_wcn_fw_layout *l, struct hes_wcn_fw_plan *out)
{
	if (!l || !out || !image_ok(&l->amss) || !image_ok(&l->m3) ||
	    !hes_wcn_fw_validate(l->amss.data, l->amss.size))
		return false;
	const struct hes_wcn_image *a = &l->amss, *m = &l->m3;
	struct hes_wcn_fw_plan p = { .amss = *a, .m3 = *m };
	p.chunks = 1 + (a->size - 1) / HES_BHI_CHUNK_BYTES;
	size_t table = p.chunks * HES_BHIE_VEC_BYTES;
	size_t first = a->size < HES_BHI_CHUNK_BYTES ? a->size : HES_BHI_CHUNK_BYTES;
	if (!hes_wcn_iova_span(l->vector_dma, table) ||
	    overlap(a->dma, a->size, m->dma, m->size) ||
	    overlap(a->dma, a->size, l->vector_dma, table) ||
	    overlap(m->dma, m->size, l->vector_dma, table) ||
	    !hes_wcn_bhi_image(a->dma, first, l->sequence, &p.bhi) ||
	    !hes_wcn_bhi_image(l->vector_dma, table, l->sequence, &p.bhie) ||
	    hes_wcn_bhie_vectors(l->vectors, l->vector_cap, a->dma, a->size) != table)
		return false;
	*out = p;
	return true;
}

bool
hes_wcn_fw_chunk(const struct hes_wcn_fw_plan *p, size_t index, struct hes_wcn_image *out)
{
	if (!p || !out || !image_ok(&p->amss) ||
	    p->chunks != 1 + (p->amss.size - 1) / HES_BHI_CHUNK_BYTES || index >= p->chunks)
		return false;
	size_t at = index * HES_BHI_CHUNK_BYTES;
	size_t n = p->amss.size - at;
	*out = (struct hes_wcn_image){
		p->amss.data + at, n < HES_BHI_CHUNK_BYTES ? n : HES_BHI_CHUNK_BYTES,
		p->amss.dma + at
	};
	return true;
}

static uint64_t
ring_bytes(const struct hes_wcn_ring *r)
{
	return (uint64_t)r->entries * HES_MHI_TRE_BYTES;
}

bool
hes_wcn_fw_init(struct hes_wcn_runtime *rt, const struct hes_wcn_fw_plan *p,
                const struct hes_wcn_ring rings[HES_RING_COUNT])
{
	struct hes_wcn_image first;
	if (!rt || !rings || !hes_wcn_qmi_fresh(&rt->qmi) ||
	    !hes_wcn_fw_chunk(p, 0, &first) || !image_ok(&p->m3) ||
	    p->bhie.addr_high || p->bhie.size != p->chunks * HES_BHIE_VEC_BYTES ||
	    !hes_wcn_iova_span(p->bhie.addr_low, p->bhie.size))
		return false;
	const uint32_t counts[HES_RING_COUNT] = {
		HES_MHI_COMMAND_ENTRIES, HES_MHI_CONTROL_ENTRIES, HES_MHI_DATA_ENTRIES,
		HES_MHI_IPCR_ENTRIES, HES_MHI_IPCR_ENTRIES
	};
	for (unsigned i = 0; i < HES_RING_COUNT; ++i) {
		const struct hes_wcn_ring *r = &rings[i];
		struct hes_wcn_post post;
		uint64_t bytes = ring_bytes(r);
		if (r->rp || r->wp || r->entries != counts[i] ||
		    !hes_wcn_mhi_post(r, &post) || !hes_wcn_iova_span(r->base, bytes) ||
		    overlap(r->base, bytes, p->amss.dma, p->amss.size) ||
		    overlap(r->base, bytes, p->m3.dma, p->m3.size) ||
		    overlap(r->base, bytes, p->bhie.addr_low, p->bhie.size))
			return false;
		for (unsigned j = 0; j < i; ++j)
			if (overlap(r->base, bytes, rings[j].base, ring_bytes(&rings[j])))
				return false;
	}
	/* All checks passed. Initialize in place; no large temporary runtime. */
	memset(rt, 0, sizeof(*rt));
	rt->state = HES_MHI_BHI;
	for (unsigned i = 0; i < HES_RING_COUNT; ++i) {
		rt->rings[i] = rings[i];
		if (i == HES_RING_CONTROL_EVENT || i == HES_RING_DATA_EVENT)
			rt->rings[i].wp = rings[i].entries - 1; /* advertise all but one event slot */
	}
	return true;
}

bool
hes_wcn_fw_transition(struct hes_wcn_runtime *rt, uint32_t mhi_status)
{
	enum hes_wcn_mhi_state next;
	if (!rt || !hes_wcn_mhi_state(mhi_status, &next) ||
	    !((rt->state == HES_MHI_BHI && next == HES_MHI_READY && (mhi_status & 1U)) ||
	      (rt->state == HES_MHI_READY && next == HES_MHI_M0)))
		return false;
	rt->state = next;
	return true;
}

bool
hes_wcn_fw_start(struct hes_wcn_runtime *rt, uint32_t channel,
                 uint8_t *tre, size_t cap, struct hes_wcn_post *out)
{
	if (!rt || !out || rt->state != HES_MHI_M0 || !rt->mission || rt->starting ||
	    (channel != HES_MHI_IPCR_TX && channel != HES_MHI_IPCR_RX) ||
	    (channel == HES_MHI_IPCR_TX ? rt->tx_started : rt->rx_started))
		return false;
	struct hes_wcn_ring *r = &rt->rings[HES_RING_COMMAND];
	struct hes_wcn_post post;
	if (!hes_wcn_mhi_post(r, &post) ||
	    !hes_wcn_mhi_cmd(tre, cap, channel, HES_MHI_START_CH))
		return false;
	rt->starting = channel;
	r->wp = post.next_wp;
	*out = post;
	return true;
}

bool
hes_wcn_fw_transfer(struct hes_wcn_runtime *rt, uint32_t channel,
                    uint64_t dma, size_t len, uint8_t *tre, size_t cap,
                    struct hes_wcn_post *out)
{
	bool tx = channel == HES_MHI_IPCR_TX;
	if (!rt || !out || rt->state != HES_MHI_M0 || !rt->mission ||
	    (!tx && channel != HES_MHI_IPCR_RX) ||
	    !(tx ? rt->tx_started : rt->rx_started) || !hes_wcn_iova_span(dma, len))
		return false;
	for (unsigned i = 0; i < HES_RING_COUNT; ++i)
		if (overlap(dma, len, rt->rings[i].base, ring_bytes(&rt->rings[i])))
			return false;
	struct hes_wcn_ring *r = &rt->rings[tx ? HES_RING_TX : HES_RING_RX];
	struct hes_wcn_post post;
	if (r->rp != r->wp || !hes_wcn_mhi_post(r, &post) ||
	    !hes_wcn_mhi_tre(tre, cap, dma, len, HES_MHI_IEOT))
		return false;
	r->wp = post.next_wp;
	if (tx)
		rt->tx_bytes = (uint16_t)len;
	else
		rt->rx_bytes = (uint16_t)len;
	*out = post;
	return true;
}

bool
hes_wcn_fw_event(struct hes_wcn_runtime *rt, enum hes_wcn_ring_id er_id,
                 uint64_t producer, const uint8_t *event, size_t len,
                 struct hes_wcn_completion *out)
{
	if (!rt || !event || !out || rt->state != HES_MHI_M0 || len != HES_MHI_TRE_BYTES ||
	    (er_id != HES_RING_CONTROL_EVENT && er_id != HES_RING_DATA_EVENT))
		return false;
	struct hes_wcn_ring *er = &rt->rings[er_id];
	if (producer < er->base || producer - er->base >= ring_bytes(er) ||
	    (producer - er->base) % HES_MHI_TRE_BYTES || er->rp >= er->entries ||
	    er->wp >= er->entries)
		return false;
	uint32_t wp = (uint32_t)((producer - er->base) / HES_MHI_TRE_BYTES);
	uint32_t mask = er->entries - 1;
	if (wp == er->rp || er->wp != ((er->rp - 1) & mask))
		return false;
	const uint8_t code = event[11], type = event[14], channel = event[15];
	enum hes_wcn_ring_id id = HES_RING_COUNT;
	struct hes_wcn_completion result = {0};
	if (type == 0x21 && code == 1 && rt->starting && er_id == HES_RING_CONTROL_EVENT) {
		id = HES_RING_COMMAND;
		result.kind = HES_WCN_COMPLETE_COMMAND;
		result.channel = rt->starting;
	} else if (type == 0x22 && code == 2 &&
	           er_id == HES_RING_DATA_EVENT &&
	           (channel == HES_MHI_IPCR_TX || channel == HES_MHI_IPCR_RX)) {
		id = channel == HES_MHI_IPCR_TX ? HES_RING_TX : HES_RING_RX;
		result.kind = id == HES_RING_TX ? HES_WCN_COMPLETE_TX : HES_WCN_COMPLETE_RX;
		result.channel = channel;
		result.bytes = get16(event + 8);
		uint16_t posted = id == HES_RING_TX ? rt->tx_bytes : rt->rx_bytes;
		if (!result.bytes || result.bytes > posted ||
		    (id == HES_RING_TX && result.bytes != posted))
			return false;
	} else if (er_id == HES_RING_CONTROL_EVENT && (type == 0x20 || type == 0x40)) {
		if (get64(event) || get16(event + 8) || event[10] || channel ||
		    (type == 0x20 ? (code != HES_MHI_M0 &&
		                       !(code == HES_MHI_READY && !rt->mission)) :
		                      (code != 2 && !(code == 1 && !rt->mission))))
			return false;
		result.kind = type == 0x20 ? HES_WCN_NOTIFY_STATE : HES_WCN_NOTIFY_EE;
		result.value = code;
	} else {
		return false;
	}
	struct hes_wcn_ring *r = id < HES_RING_COUNT ? &rt->rings[id] : NULL;
	if (r && (r->rp >= r->entries || r->wp >= r->entries || r->rp == r->wp ||
	          get64(event) != r->base + (uint64_t)r->rp * HES_MHI_TRE_BYTES))
		return false;
	if (id == HES_RING_COMMAND) {
		if (rt->starting == HES_MHI_IPCR_TX)
			rt->tx_started = true;
		else
			rt->rx_started = true;
		rt->starting = 0;
	}
	if (r)
		r->rp = (r->rp + 1) & (r->entries - 1);
	if (id == HES_RING_TX)
		rt->tx_bytes = 0;
	if (id == HES_RING_RX)
		rt->rx_bytes = 0;
	if (result.kind == HES_WCN_NOTIFY_EE && code == 2)
		rt->mission = true;
	/* Advance the host's last available event slot, not the producer head. */
	er->wp = (er->wp + 1) & mask;
	result.recycle_db = er->base + (uint64_t)er->wp * HES_MHI_TRE_BYTES;
	er->rp = (er->rp + 1) & mask;
	*out = result;
	return true;
}

bool
hes_wcn_fw_wlfw(struct hes_wcn_runtime *rt, const struct hes_wcn_qmi_config *config,
                const struct hes_wcn_ipcr *io, size_t server_len)
{
	if (!rt || rt->state != HES_MHI_M0 || !rt->mission || !rt->tx_started || !rt->rx_started ||
	    !hes_wcn_qmi_fresh(&rt->qmi) || !io || !io->exchange || !io->receive ||
	    !io->tx || !io->rx || !config || server_len > io->rx_cap ||
	    !hes_wcn_qmi_init(&rt->qmi, config, io->rx, server_len, 1))
		return false;
	const size_t segments = 1 + (config->bdf_size - 1) / HES_WLFW_BDF_BYTES;
	const size_t max_steps = 32 + 2 * segments;
	for (size_t step = 0; step < max_steps; ++step) {
		if (rt->qmi.phase == HES_WLFW_DONE)
			return rt->qmi.fw_ready && rt->qmi.fw_mem_ready &&
			       rt->qmi.mem_acknowledged && rt->qmi.acknowledged == config->bdf_size;
		if (rt->qmi.phase == HES_WLFW_FAILED)
			return false;
		if (hes_wcn_qmi_can_request(&rt->qmi)) {
			size_t n = hes_wcn_qmi_request(&rt->qmi, io->tx, io->tx_cap);
			if (!n)
				return false;
			const size_t reply = io->exchange(io->ctx, rt, n);
			if (!reply || reply > io->rx_cap ||
			    !hes_wcn_qmi_response(&rt->qmi, io->rx, reply) ||
			    rt->qmi.phase == HES_WLFW_FAILED)
				return false;
		} else if (hes_wcn_qmi_awaiting_indication(&rt->qmi)) {
			const size_t n = io->receive(io->ctx, rt);
			if (!n || n > io->rx_cap ||
			    !hes_wcn_qmi_indication(&rt->qmi, io->rx, n) ||
			    rt->qmi.phase == HES_WLFW_FAILED)
				return false;
		} else {
			return false;
		}
	}
	return false;
}
