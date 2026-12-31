/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#include "HesWcn7850Hw.h"
#include "HesWcn7850Proto.h"
#include "HesWcn7850Wire.h"

static bool
span_valid(uint64_t addr, uint64_t bytes)
{
	return bytes != 0 && bytes - 1 <= UINT64_MAX - addr;
}

bool
hes_wcn_pci_header(const uint8_t *cfg, size_t len)
{
	return cfg && len >= HES_WCN_PCI_HEADER_BYTES &&
	       get16(cfg) == HES_WCN_VENDOR_ID && get16(cfg + 2) == HES_WCN_DEVICE_ID &&
	       (get32(cfg + 8) >> 8) == HES_WCN_CLASS && (cfg[14] & 0x7fU) == 0;
}

bool
hes_wcn_bar0(uint32_t mask_low, uint32_t mask_high, uint64_t base,
             struct hes_wcn_bar *out)
{
	uint32_t flags = mask_low & 15U;
	uint32_t size = ~(mask_low & ~UINT32_C(15)) + 1U;

	/* Below 4 GiB the upper mask of a 64-bit BAR must be all ones.
	 * A zero low address mask wraps size to zero and is never usable here. */
	if (!out || (flags != 0 && flags != 4) || (flags == 4 && mask_high != UINT32_MAX) ||
	    size < 4096 || (size & (size - 1)) || size > HES_WCN_OBSERVED_EP_SIZE ||
	    (base & (size - 1)) || base < HES_WCN_OBSERVED_EP_BASE ||
	    base - HES_WCN_OBSERVED_EP_BASE > HES_WCN_OBSERVED_EP_SIZE - size)
		return false;

	*out = (struct hes_wcn_bar){ (uint32_t)base | flags, 0, size, flags == 4 };
	return true;
}

bool
hes_wcn_iatu(enum hes_wcn_atu_direction dir, uint32_t region,
             enum hes_wcn_atu_type type, uint64_t source, uint64_t target,
             uint64_t bytes, struct hes_wcn_atu *out)
{
	if (!out || (dir != HES_WCN_OUTBOUND && dir != HES_WCN_INBOUND) ||
	    region >= HES_WCN_IATU_SIZE / 0x200U ||
	    ((source | target | bytes) & 0xfffU) ||
	    !span_valid(source, bytes) || !span_valid(target, bytes))
		return false;
	if (type != HES_WCN_MEM &&
	    !(type == HES_WCN_CFG0 && dir == HES_WCN_OUTBOUND &&
	      target == (HES_WCN_EP_RID << 16) && bytes == 4096))
		return false;

	/* No dependency on extended upper-limit or increase-region-size support. */
	uint64_t last = source + (bytes - 1);
	if ((source >> 32) != (last >> 32))
		return false;

	*out = (struct hes_wcn_atu){
		.offset = region * 0x200U + (dir == HES_WCN_INBOUND ? 0x100U : 0),
		.ctrl1 = (uint32_t)type, .ctrl2 = UINT32_C(1) << 31,
		.base_low = (uint32_t)source, .base_high = (uint32_t)(source >> 32),
		.limit = (uint32_t)last,
		.target_low = (uint32_t)target, .target_high = (uint32_t)(target >> 32)
	};
	return true;
}

bool
hes_wcn_iova_span(uint64_t addr, uint64_t bytes)
{
	return addr >= HES_WCN_IOVA_BASE && addr < HES_WCN_IPA_IOVA &&
	       bytes != 0 && bytes <= HES_WCN_IPA_IOVA - addr;
}

bool
hes_wcn_mhi_state(uint32_t status, enum hes_wcn_mhi_state *out)
{
	uint32_t state = (status >> 8) & 0xffU;

	if (!out || status == UINT32_MAX || (state > HES_MHI_BHI && state != HES_MHI_SYS_ERR))
		return false;
	*out = (status & 4U) ? HES_MHI_SYS_ERR : (enum hes_wcn_mhi_state)state;
	return true;
}

static bool
ring_valid(const struct hes_wcn_ring *r)
{
	if (!r || r->entries < 2 || (r->entries & (r->entries - 1)) ||
	    r->wp >= r->entries || r->rp >= r->entries)
		return false;
	uint64_t bytes = (uint64_t)r->entries * HES_MHI_TRE_BYTES;
	return r->base && !(r->base & (bytes - 1)) && span_valid(r->base, bytes);
}

static uint64_t
ring_slot(const struct hes_wcn_ring *r, uint32_t index)
{
	return r->base + (uint64_t)index * HES_MHI_TRE_BYTES;
}

bool
hes_wcn_mhi_post(const struct hes_wcn_ring *ring, struct hes_wcn_post *out)
{
	if (!out || !ring_valid(ring))
		return false;

	uint32_t next = (ring->wp + 1) & (ring->entries - 1);
	if (next == ring->rp)
		return false;
	*out = (struct hes_wcn_post){
		.slot = ring_slot(ring, ring->wp),
		.doorbell = ring_slot(ring, next),
		.next_wp = next
	};
	return true;
}

bool
hes_wcn_mhi_db_offset(uint32_t table, uint32_t index, uint32_t count,
                      uint32_t bar_size, uint32_t *out)
{
	if (!out || !table || (table & 7U) || index >= count ||
	    table >= bar_size || count > (bar_size - table) / 8U)
		return false;
	*out = table + index * 8U;
	return true;
}

static bool
ipcr_channel(uint32_t channel)
{
	return channel == HES_MHI_IPCR_TX || channel == HES_MHI_IPCR_RX;
}

bool
hes_wcn_mhi_channel(uint8_t *dst, size_t cap, uint32_t channel,
                    const struct hes_wcn_ring *ring)
{
	if (!dst || cap < HES_MHI_CHANNEL_BYTES || !ipcr_channel(channel) ||
	    !ring_valid(ring) || ring->entries != HES_MHI_IPCR_ENTRIES ||
	    ring->wp != 0 || ring->rp != 0)
		return false;

	put32(dst, 1U | (2U << 8)); /* ENABLED, burst disabled, no polling */
	put32(dst + 4, channel == HES_MHI_IPCR_TX ? 1U : 2U);
	put32(dst + 8, HES_MHI_IPCR_ER);
	put64(dst + 12, ring->base);
	put64(dst + 20, (uint64_t)ring->entries * HES_MHI_TRE_BYTES);
	put64(dst + 28, ring->base);
	put64(dst + 36, ring->base);
	return true;
}

bool
hes_wcn_mhi_tre(uint8_t *dst, size_t cap, uint64_t dma, size_t bytes, uint32_t flags)
{
	const uint32_t allowed = HES_MHI_CHAIN | HES_MHI_IEOB | HES_MHI_IEOT | HES_MHI_BEI;
	if (!dst || cap < HES_MHI_TRE_BYTES || !dma || (dma & 3U) ||
	    bytes > UINT16_MAX || !span_valid(dma, bytes) || (flags & ~allowed))
		return false;
	put64(dst, dma);
	put32(dst + 8, (uint32_t)bytes);
	put32(dst + 12, (2U << 16) | flags);
	return true;
}

bool
hes_wcn_mhi_cmd(uint8_t *dst, size_t cap, uint32_t channel, enum hes_wcn_mhi_cmd cmd)
{
	if (!dst || cap < HES_MHI_TRE_BYTES || !ipcr_channel(channel) ||
	    (cmd != HES_MHI_RESET_CH && cmd != HES_MHI_STOP_CH && cmd != HES_MHI_START_CH))
		return false;
	put64(dst, 0);
	put32(dst + 8, 0);
	put32(dst + 12, (channel << 24) | ((uint32_t)cmd << 16));
	return true;
}

static bool
image_valid(uint64_t dma, uint64_t bytes)
{
	return dma && !(dma & 0xfffU) && span_valid(dma, bytes);
}

bool
hes_wcn_bhi_image(uint64_t dma, uint64_t bytes, uint32_t sequence,
                  struct hes_wcn_bhi *out)
{
	if (!out || !image_valid(dma, bytes) || bytes > UINT32_MAX ||
	    sequence == 0 || sequence > 0x3fffffffU)
		return false;
	*out = (struct hes_wcn_bhi){
		(uint32_t)dma, (uint32_t)(dma >> 32), (uint32_t)bytes, sequence
	};
	return true;
}

size_t
hes_wcn_bhie_vectors(uint8_t *dst, size_t cap, uint64_t dma, uint64_t image_bytes)
{
	if (!dst || !image_valid(dma, image_bytes))
		return 0;
	uint64_t count = 1 + (image_bytes - 1) / HES_BHI_CHUNK_BYTES;
	if (count > cap / HES_BHIE_VEC_BYTES || count > UINT32_MAX / HES_BHIE_VEC_BYTES)
		return 0;

	for (size_t i = 0; i < count; ++i) {
		uint64_t offset = (uint64_t)i * HES_BHI_CHUNK_BYTES;
		uint64_t rest = image_bytes - offset;
		uint8_t *entry = dst + i * HES_BHIE_VEC_BYTES;
		put64(entry, dma + offset);
		put64(entry + 8, rest < HES_BHI_CHUNK_BYTES ? rest : HES_BHI_CHUNK_BYTES);
	}
	return (size_t)count * HES_BHIE_VEC_BYTES;
}

static size_t
qrtr_bytes(const struct hes_wcn_qrtr *p, size_t header)
{
	if (p->type < HES_QRTR_DATA || p->type > HES_QRTR_DEL_LOOKUP || !p->len ||
	    p->len > UINT32_MAX - header - 3U ||
	    p->len > SIZE_MAX - header - 3U)
		return 0;
	if (p->type != HES_QRTR_DATA && p->type != HES_QRTR_RESUME_TX &&
	    p->dst_port != HES_QRTR_CTRL_PORT)
		return 0;
	if ((p->type == HES_QRTR_NEW_SERVER || p->type == HES_QRTR_RESUME_TX) &&
	    p->len < 20)
		return 0;
	return header + ((p->len + 3U) & ~(size_t)3U);
}

size_t
hes_wcn_qrtr_encode(uint8_t *dst, size_t cap, const struct hes_wcn_qrtr *pkt)
{
	if (!dst || !pkt || !pkt->payload)
		return 0;
	size_t total = qrtr_bytes(pkt, HES_QRTR_HEADER_BYTES);
	if (!total || cap < total)
		return 0;

	put32(dst, 1);
	put32(dst + 4, pkt->type);
	put32(dst + 8, pkt->src_node);
	put32(dst + 12, pkt->src_port);
	put32(dst + 16, pkt->confirm_rx);
	put32(dst + 20, (uint32_t)pkt->len);
	put32(dst + 24, pkt->dst_node);
	put32(dst + 28, pkt->dst_port);
	if (pkt->payload != dst + HES_QRTR_HEADER_BYTES) {
		for (size_t i = 0; i < pkt->len; ++i)
			dst[HES_QRTR_HEADER_BYTES + i] = pkt->payload[i];
	}
	for (size_t i = HES_QRTR_HEADER_BYTES + pkt->len; i < total; ++i)
		dst[i] = 0;
	return total;
}

bool
hes_wcn_qrtr_decode(const uint8_t *src, size_t len, struct hes_wcn_qrtr *out)
{
	if (!src || !out || !len || (len & 3U))
		return false;
	struct hes_wcn_qrtr p = {0};
	size_t header;
	if (src[0] == 1) {
		header = HES_QRTR_HEADER_BYTES;
		if (len < header || get32(src) != 1 || get32(src + 16) > 1)
			return false;
		p.type = get32(src + 4);
		p.src_node = get32(src + 8);
		p.src_port = get32(src + 12);
		p.confirm_rx = get32(src + 16) != 0;
		p.len = get32(src + 20);
		p.dst_node = get32(src + 24);
		p.dst_port = get32(src + 28);
	} else if (src[0] == 3) {
		if (len < HES_QRTR_V2_HEADER_BYTES)
			return false;
		header = HES_QRTR_V2_HEADER_BYTES + src[3];
		p.type = src[1];
		p.confirm_rx = (src[2] & 1U) != 0;
		p.len = get32(src + 4);
		p.src_node = get16(src + 8);
		p.src_port = get16(src + 10);
		p.dst_node = get16(src + 12);
		p.dst_port = get16(src + 14);
		if (p.src_port == (uint16_t)HES_QRTR_CTRL_PORT)
			p.src_port = HES_QRTR_CTRL_PORT;
		if (p.dst_port == (uint16_t)HES_QRTR_CTRL_PORT)
			p.dst_port = HES_QRTR_CTRL_PORT;
	} else {
		return false;
	}
	if (p.dst_port == 0xffffU)
		p.dst_port = HES_QRTR_CTRL_PORT;
	if (header > len || p.len > len - header || qrtr_bytes(&p, header) != len)
		return false;
	p.payload = src + header;
	*out = p;
	return true;
}

/* Includes the H4 discriminator. */
static size_t
h4_header(uint8_t type)
{
	switch (type) {
	case HES_H4_CMD:
	case HES_H4_SCO: return 4;
	case HES_H4_EVT: return 3;
	case HES_H4_ACL: return 5;
	default:         return 0;
	}
}

static bool
h4_field_valid(uint8_t type, uint16_t field)
{
	switch (type) {
	case HES_H4_CMD: return (field >> 10) != 0;
	case HES_H4_EVT: return field != 0 && field <= UINT8_MAX;
	case HES_H4_ACL: /* reserved BC value */
		return (field & 0xc000U) != 0xc000U && (field & 0xfffU) <= 0xeffU;
	case HES_H4_SCO: /* two reserved high bits */
		return !(field & 0xc000U) && (field & 0xfffU) <= 0xeffU;
	default: return false;
	}
}

static size_t
h4_parse(const uint8_t *src, size_t len, struct hes_wcn_h4 *p)
{
	if (!src || !len)
		return 0;
	size_t header = h4_header(src[0]);
	if (!header || len < header)
		return 0;
	p->type = src[0];
	p->field = p->type == HES_H4_EVT ? src[1] : get16(src + 1);
	p->len = p->type == HES_H4_ACL ? get16(src + 3) : src[header - 1];
	if (!h4_field_valid(p->type, p->field) || p->len > SIZE_MAX - header)
		return 0;
	p->payload = src + header;
	return header + p->len;
}

size_t
hes_wcn_h4_size(const uint8_t *src, size_t len)
{
	struct hes_wcn_h4 p;
	return h4_parse(src, len, &p);
}

size_t
hes_wcn_h4_decode(const uint8_t *src, size_t len, struct hes_wcn_h4 *out)
{
	struct hes_wcn_h4 p;
	size_t total = h4_parse(src, len, &p);
	if (!out || !total || total > len)
		return 0;
	*out = p;
	return total;
}

size_t
hes_wcn_h4_encode(uint8_t *dst, size_t cap, const struct hes_wcn_h4 *pkt)
{
	if (!dst || !pkt || (!pkt->payload && pkt->len))
		return 0;
	size_t header = h4_header(pkt->type);
	if (!header || !h4_field_valid(pkt->type, pkt->field) ||
	    pkt->len > (pkt->type == HES_H4_ACL ? UINT16_MAX : UINT8_MAX) ||
	    cap < header || pkt->len > cap - header)
		return 0;

	dst[0] = pkt->type;
	if (pkt->type == HES_H4_EVT)
		dst[1] = (uint8_t)pkt->field;
	else
		put16(dst + 1, pkt->field);
	if (pkt->type == HES_H4_ACL)
		put16(dst + 3, (uint16_t)pkt->len);
	else
		dst[header - 1] = (uint8_t)pkt->len;
	for (size_t i = 0; i < pkt->len; ++i)
		dst[header + i] = pkt->payload[i];
	return header + pkt->len;
}

static size_t
h4_command(uint8_t *dst, size_t cap, uint16_t opcode)
{
	const struct hes_wcn_h4 cmd = { HES_H4_CMD, opcode, NULL, 0 };
	return hes_wcn_h4_encode(dst, cap, &cmd);
}

size_t
hes_wcn_h4_reset(uint8_t *dst, size_t cap)
{
	return h4_command(dst, cap, 0x0c03);
}

size_t
hes_wcn_h4_read_version(uint8_t *dst, size_t cap)
{
	return h4_command(dst, cap, 0x1001);
}
