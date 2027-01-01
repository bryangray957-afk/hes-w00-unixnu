/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#include "HesWcn7850StageProto.h"
#include "HesWcn7850Wire.h"

#ifdef KERNEL
#include <sys/errno.h>
#else
#include <errno.h>
#endif

bool
hes_wcn_stage_plan(const struct hes_wcn_reservation *r, struct hes_wcn_stage1 *out)
{
	if (!r || !out || r->ncb < 3 || r->ncb > 128 ||
	    r->rc_sid > 0x7fffU || r->ep_sid > 0x7fffU ||
	    r->rc_sid != HES_WCN_RC_SID || r->ep_sid != HES_WCN_EP_SID)
		return false;
	const struct hes_wcn_stage1 *s = &r->context;
	if (s->bank >= r->ncb - 2 || !s->asid || s->asid > UINT8_MAX ||
	    !s->ttbr0 || s->ttbr0 >> 40 || (s->ttbr0 & (HES_WCN_DMA_PAGE - 1)))
		return false;
	uint32_t word = s->bank / 64;
	if (((r->reserved[word] | r->shared[word]) >> (s->bank % 64)) & 1U ||
	    (r->used_asids[s->asid / 64] >> (s->asid % 64)) & 1U)
		return false;
	*out = *s;
	return true;
}

bool
hes_wcn_stage_blob(enum hes_wcn_blob_kind kind, const uint8_t *data, size_t size)
{
	struct hes_wcn_bt_tlv tlv;
	struct hes_wcn_bt_nvm nvm;
	if (!data || !size)
		return false;
	switch (kind) {
	case HES_WCN_AMSS:
		return size <= HES_WCN_POOL_SIZE && hes_wcn_fw_validate(data, size);
	case HES_WCN_M3:
		return size <= HES_WCN_M3_MAX;
	case HES_WCN_BDF:
		return size <= HES_WCN_BDF_MAX;
	case HES_WCN_BT_PATCH:
		return size <= HES_WCN_BT_MAX &&
		       hes_wcn_bt_patch_parse(data, size, &tlv);
	case HES_WCN_BT_NVM:
		return size <= HES_WCN_BT_MAX &&
		       hes_wcn_bt_nvm_parse(data, size, &nvm);
	default:
		return false;
	}
}

static bool
dma_aligned(const void *ptr, uint64_t dma)
{
	return ptr && !(((uintptr_t)ptr | dma) & (HES_WCN_DMA_PAGE - 1)) &&
	       dma >= HES_WCN_IOVA_BASE + HES_WCN_MSI_SIZE;
}

static bool
aliases(const uint8_t *a, size_t n, const uint8_t *b, size_t m)
{
	uintptr_t x = (uintptr_t)a, y = (uintptr_t)b;
	return x <= y ? y - x < n : x - y < m;
}

bool
hes_wcn_stage_prepare(const struct hes_wcn_fw_layout *l, const uint8_t *bdf,
                      size_t size, struct hes_wcn_fw_plan *out)
{
	if (!l || !out || !hes_wcn_stage_blob(HES_WCN_BDF, bdf, size) ||
	    !hes_wcn_stage_blob(HES_WCN_M3, l->m3.data, l->m3.size) ||
	    !dma_aligned(l->amss.data, l->amss.dma) || !dma_aligned(l->m3.data, l->m3.dma) ||
	    !dma_aligned(l->vectors, l->vector_dma) || !l->vector_cap ||
	    l->vector_cap > HES_WCN_DMA_PAGE ||
	    l->amss.size > HES_WCN_POOL_SIZE - l->m3.size - l->vector_cap ||
	    aliases(l->amss.data, l->amss.size, l->m3.data, l->m3.size) ||
	    aliases(l->vectors, l->vector_cap, l->amss.data, l->amss.size) ||
	    aliases(l->vectors, l->vector_cap, l->m3.data, l->m3.size) ||
	    aliases(l->vectors, l->vector_cap, bdf, size))
		return false;
	/* Also checks the staged ELF, aperture, IOVA overlap and vector capacity
	 * before producing the first byte of the BHIe table. */
	return hes_wcn_fw_prepare(l, out);
}

int
hes_wcn_apple80211(unsigned long command, const void *request, size_t request_size,
                   size_t capacity, const uint8_t mac[6], struct hes_wcn_ioctl_reply *out)
{
	if (command != HES_WCN_SIOCGA80211 && command != HES_WCN_SIOCSA80211)
		return EOPNOTSUPP;
	if (!request || !out || request_size != HES_WCN_REQ_BYTES || capacity > HES_WCN_DATA_MAX)
		return EINVAL;
	const uint8_t *req = request;
	uint32_t type = get32(req + 16), len = get32(req + 24);
	if (len > capacity || (len && len < 4))
		return EINVAL;
	if (command == HES_WCN_SIOCSA80211) {
		if (type == HES_WCN_IOC_POWER && len > 4 && len < 24)
			return EINVAL;
		if (type == HES_WCN_IOC_SCAN || type == HES_WCN_IOC_ASSOCIATE)
			return len ? ENETDOWN : EINVAL;
		return EOPNOTSUPP;
	}

	struct hes_wcn_ioctl_reply reply = {0};
	switch (type) {
	case HES_WCN_IOC_STATE:        /* INIT */
	case HES_WCN_IOC_POWER:        /* one radio, off */
	case HES_WCN_IOC_ASSOC_RESULT: /* no result */
	case HES_WCN_IOC_ASSOC_STATUS: /* no successful association */
		if (type == HES_WCN_IOC_ASSOC_RESULT)
			reply.value = 0xffffU;
		if (type == HES_WCN_IOC_ASSOC_STATUS)
			reply.value = 1;
		if (len == 4) {
			reply.length = 4;
			put32(reply.data, reply.value);
		} else if (len) {
			bool power = type == HES_WCN_IOC_POWER;
			reply.length = power ? 24 : 8;
			put32(reply.data, 1);
			put32(reply.data + 4, power ? 1 : reply.value);
		}
		break;
	case HES_WCN_IOC_SSID:
		reply.length = 40;
		put32(reply.data, 1);
		break;
	case HES_WCN_IOC_BSSID:
	case HES_WCN_IOC_MAC: {
		/* Raw ether_addr or versioned, zero-padded address record. */
		reply.length = len == 6 ? 6 : 12;
		if (len < reply.length)
			return EINVAL;
		if (len != 6)
			put32(reply.data, 1);
		if (type == HES_WCN_IOC_MAC) {
			if (!mac || (mac[0] & 1U) ||
			    !(mac[0] | mac[1] | mac[2] | mac[3] | mac[4] | mac[5]))
				return ENETDOWN;
			for (unsigned i = 0; i < 6; ++i)
				reply.data[(len == 6 ? 0 : 4) + i] = mac[i];
		}
		break;
	}
	default:
		return EOPNOTSUPP;
	}
	if (len < reply.length)
		return EINVAL;
	*out = reply;
	return 0;
}

bool
hes_wcn_uart_divider(uint64_t root_hz, uint32_t baud, uint32_t *cfg)
{
	if (!cfg || !root_hz || (baud != HES_BT_BAUD_INITIAL && baud != HES_BT_BAUD_DOWNLOAD))
		return false;
	uint64_t target = (uint64_t)baud * 16;
	if (root_hz > target * 4095)
		return false;
	uint64_t divisor = (root_hz + target / 2) / target;
	if (!divisor)
		return false;
	/* Compare the unrounded line rate against a 2% tolerance. */
	uint64_t ideal = divisor * target;
	uint64_t error = root_hz > ideal ? root_hz - ideal : ideal - root_hz;
	if (error * 100 > ideal * 2)
		return false;
	*cfg = (uint32_t)(divisor << 4) | 1U;
	return true;
}
