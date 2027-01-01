/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#include "HesUsbHostProto.h"

bool hes_dwc3_version(uint32_t gsnpsid, uint32_t ver_number,
                      struct hes_dwc3_version *out)
{
	uint32_t family = gsnpsid >> 16;
	if (!out)
		return false;
	switch (family) {
	case HES_DWC3_USB3:
		ver_number = gsnpsid & 0xffffu;
		if (!ver_number || ver_number == 0xffffu)
			return false;
		break;
	case HES_DWC3_USB31:
	case HES_DWC3_USB32:
		if (!ver_number || ver_number == UINT32_MAX)
			return false;
		break;
	default:
		return false;
	}
	*out = (struct hes_dwc3_version){ (enum hes_dwc3_ip)family, ver_number };
	return true;
}

bool hes_dwc3_host_gctl(uint32_t gctl, uint32_t hwparams0, uint32_t *out)
{
	uint32_t mode = hwparams0 & 3u;
	if (!out || (mode != 1u && mode != 2u) || (gctl & HES_GCTL_CORESOFTRESET))
		return false;
	*out = (gctl & ~HES_GCTL_PRTCAPDIR) | HES_GCTL_HOST | HES_GCTL_DSBLCLKGTNG;
	return true;
}

static uint32_t with_bit(uint32_t word, uint32_t mask, bool set)
{
	return set ? word | mask : word & ~mask;
}

uint32_t hes_dwc3_guctl_sparse(uint32_t guctl, bool enable)
{
	return with_bit(guctl, HES_GUCTL_SPRSCTRLTRANSEN, enable);
}

uint32_t hes_dwc3_guctl_refclkper(uint32_t guctl)
{
	return (guctl & HES_GUCTL_REFCLKPER) >> 22;
}

uint32_t hes_dwc3_gusb2phycfg(uint32_t value, bool suspend)
{
	return with_bit(value, HES_USB2_SUSPHY, suspend);
}

uint32_t hes_dwc3_gusb3pipectl(uint32_t value, bool suspend)
{
	return with_bit(value, HES_USB3_SUSPHY, suspend);
}

bool hes_dwc3_grxfsiz_depth(enum hes_dwc3_ip ip, uint32_t value, uint32_t *words)
{
	if (!words || value == UINT32_MAX)
		return false;
	switch (ip) {
	case HES_DWC3_USB3:
		value &= 0xffffu;
		break;
	case HES_DWC3_USB31:
	case HES_DWC3_USB32:
		value &= 0x7fffu;
		break;
	default:
		return false;
	}
	if (!value)
		return false;
	*words = value;
	return true;
}

/* Validate even caller-constructed snapshots. Bound counts and bases before
 * doing arithmetic. Include doorbell zero and the runtime header. */
static bool layout_valid(const struct hes_xhci_caps *c)
{
	if (!c || c->version < 0x100u || c->version >= 0x200u ||
	    c->op < 0x20u || c->op > 0xfcu || (c->op & 3u) ||
	    !c->slots || c->slots > 255 || !c->ports || c->ports > 255 ||
	    !c->interrupters || c->interrupters > 1024 ||
	    c->doorbells >= HES_XHCI_BYTES || (c->doorbells & 3u) ||
	    c->runtime >= HES_XHCI_BYTES || (c->runtime & 31u))
		return false;

	uint32_t op_end = c->op + HES_XHCI_PORTSC1 + c->ports * HES_XHCI_PORT_STRIDE;
	uint32_t db_end = c->doorbells + (c->slots + 1u) * 4u;
	uint32_t rt_end = c->runtime + (c->interrupters + 1u) * 32u;
	return op_end <= c->doorbells && op_end <= c->runtime &&
	       db_end <= HES_XHCI_BYTES && rt_end <= HES_XHCI_BYTES &&
	       (db_end <= c->runtime || rt_end <= c->doorbells);
}

bool hes_xhci_caps_decode(const uint32_t *regs, size_t count, struct hes_xhci_caps *out)
{
	if (!regs || count < 8 || !out)
		return false;
	uint32_t cap = regs[HES_XHCI_CAPLENGTH / 4];
	uint32_t hcs = regs[HES_XHCI_HCSPARAMS1 / 4];
	uint32_t hcs2 = regs[HES_XHCI_HCSPARAMS2 / 4];
	uint32_t hcc = regs[HES_XHCI_HCCPARAMS1 / 4];
	struct hes_xhci_caps c = {
		.version = cap >> 16, .op = cap & 0xffu,
		.doorbells = regs[HES_XHCI_DBOFF / 4] & ~3u,
		.runtime = regs[HES_XHCI_RTSOFF / 4] & ~31u,
		.slots = hcs & 0xffu, .ports = hcs >> 24,
		.interrupters = (hcs >> 8) & 0x7ffu,
		.scratchpads = ((hcs2 >> 16) & 0x3e0u) | (hcs2 >> 27),
		.context_bytes = (hcc & 4u) ? 64u : 32u, .ac64 = (hcc & 1u) != 0
	};
	if (!layout_valid(&c) || hcc == UINT32_MAX || hcs2 == UINT32_MAX)
		return false;
	*out = c;
	return true;
}

bool hes_xhci_cap_offset(const struct hes_xhci_caps *caps, uint32_t dword, uint32_t *out)
{
	if (!out || !layout_valid(caps) || dword >= caps->op / 4u)
		return false;
	*out = dword * 4u;
	return true;
}

bool hes_xhci_op_offset(const struct hes_xhci_caps *caps, uint32_t reg, uint32_t *out)
{
	if (!out || !layout_valid(caps))
		return false;
	switch (reg) {
	case HES_XHCI_USBCMD:
	case HES_XHCI_USBSTS:
	case HES_XHCI_PAGESIZE:
	case HES_XHCI_DNCTRL:
	case HES_XHCI_CRCR:
	case HES_XHCI_CRCR + 4:
	case HES_XHCI_DCBAAP:
	case HES_XHCI_DCBAAP + 4:
	case HES_XHCI_CONFIG:
		*out = caps->op + reg;
		return true;
	default:
		return false;
	}
}

bool hes_xhci_port_offset(const struct hes_xhci_caps *caps, uint32_t port, uint32_t *out)
{
	if (!out || !layout_valid(caps) || !port || port > caps->ports)
		return false;
	*out = caps->op + HES_XHCI_PORTSC1 + (port - 1u) * HES_XHCI_PORT_STRIDE;
	return true;
}

bool hes_xhci_doorbell_offset(const struct hes_xhci_caps *caps, uint32_t slot, uint32_t *out)
{
	if (!out || !layout_valid(caps) || slot > caps->slots)
		return false;
	*out = caps->doorbells + 4u * slot;
	return true;
}

bool hes_xhci_interrupter_offset(const struct hes_xhci_caps *caps, uint32_t index, uint32_t *out)
{
	if (!out || !layout_valid(caps) || index >= caps->interrupters)
		return false;
	*out = caps->runtime + (index + 1u) * 32u;
	return true;
}

bool hes_xhci_port_decode(uint32_t portsc, struct hes_xhci_port *out)
{
	if (!out || portsc == UINT32_MAX)
		return false;
	*out = (struct hes_xhci_port){
		.connected = (portsc & HES_PORT_CCS) != 0,
		.enabled = (portsc & HES_PORT_PED) != 0,
		.overcurrent = (portsc & HES_PORT_OCA) != 0,
		.resetting = (portsc & HES_PORT_PR) != 0,
		.powered = (portsc & HES_PORT_PP) != 0,
		.link_state = (portsc >> 5) & 15u, .speed_id = (portsc >> 10) & 15u,
		.changes = portsc & HES_PORT_CHANGES
	};
	return true;
}

uint32_t hes_xhci_port_filter(uint32_t portsc, uint32_t ack)
{
	return portsc & (~HES_PORT_CHANGES | ack);
}

bool hes_xhci_port_ack_write(uint32_t portsc, uint32_t ack, uint32_t *out)
{
	if (!out || portsc == UINT32_MAX || (ack & ~HES_PORT_CHANGES))
		return false;
	/* PED is write-one-to-disable. Never replay reset or link strobes.
	 * Write reserved-zero bits as zero. Preserve power, indicator and wakes. */
	uint32_t actions = HES_PORT_PED | HES_PORT_PR | HES_PORT_LWS | HES_PORT_WPR;
	*out = hes_xhci_port_filter(portsc, ack) & ~(actions | 0x31000004u);
	return true;
}

static uint32_t get_le32(const uint8_t *p)
{
	return (uint32_t)p[0] | (uint32_t)p[1] << 8 |
	       (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static void put_le32(uint8_t *p, uint32_t value)
{
	for (unsigned i = 0; i < 4; ++i)
		p[i] = (uint8_t)(value >> (8u * i));
}

/* A single buffer must not straddle a 64 KiB boundary. The subtraction
 * also bounds the last byte at the top of the 64-bit address space. */
static bool buffer_valid(uint64_t addr, uint32_t bytes)
{
	return !bytes || (addr && bytes <= 65536u - (addr & 0xffffu));
}

static bool pointer_valid(uint64_t addr, uint32_t alignment)
{
	return addr && !(addr & (alignment - 1u));
}

#define TRB_CYCLE      (1u << 0)
#define TRB_TC         (1u << 1)
#define TRB_ISP        (1u << 2)
#define TRB_ED         (1u << 2)
#define TRB_IOC        (1u << 5)
#define TRB_IDT        (1u << 6)
#define TRB_DIR        (1u << 16)

/* The small supported subset uses interrupter zero, no streams and one
 * buffer per TD. Reject stray fields instead of silently truncating them. */
static bool pack_trb(const struct hes_trb *t, uint32_t w[4])
{
	bool transfer = t->type == HES_TRB_TRANSFER_EVENT;
	bool event = transfer || t->type == HES_TRB_COMMAND_COMPLETION ||
	             t->type == HES_TRB_PORT_CHANGE;
	bool buffer = t->type == HES_TRB_NORMAL || t->type == HES_TRB_DATA;
	bool stage = t->type == HES_TRB_DATA || t->type == HES_TRB_STATUS;
	bool slot_command = t->type == HES_TRB_DISABLE_SLOT || t->type == HES_TRB_ADDRESS_DEVICE ||
	                    t->type == HES_TRB_CONFIGURE_ENDPOINT || t->type == HES_TRB_EVALUATE_CONTEXT;

	if (t->slot > 255 || t->port > 255 || t->endpoint > 31 || t->completion > 255 ||
	    (t->slot && !(slot_command || transfer || t->type == HES_TRB_COMMAND_COMPLETION)) ||
	    (t->port && t->type != HES_TRB_PORT_CHANGE) || (t->endpoint && !transfer) ||
	    (t->completion != 0) != event || (t->event_data && !transfer) ||
	    (t->length && !buffer && !transfer && t->type != HES_TRB_SETUP) ||
	    (t->ioc && !(buffer || t->type == HES_TRB_STATUS || t->type == HES_TRB_LINK)) ||
	    (t->isp && !buffer) || (t->in && !stage) || (t->toggle && t->type != HES_TRB_LINK))
		return false;

	uint32_t control = ((uint32_t)t->type << 10) | (t->cycle ? TRB_CYCLE : 0u) |
	                   (t->slot << 24) | (t->endpoint << 16);
	if (t->ioc)
		control |= TRB_IOC;
	if (t->in)
		control |= TRB_DIR;
	if (t->isp)
		control |= TRB_ISP;

	uint64_t parameter = t->parameter;
	switch (t->type) {
	case HES_TRB_NORMAL:
	case HES_TRB_DATA:
		if (!buffer_valid(parameter, t->length) ||
		    (t->type == HES_TRB_DATA && (!t->length || t->length > 65535u)))
			return false;
		break;
	case HES_TRB_SETUP:
		if (t->length != 8)
			return false;
		control |= TRB_IDT;
		if (parameter >> 48) /* wLength requires a data stage */
			control |= ((parameter & 0x80u) ? 3u : 2u) << 16;
		break;
	case HES_TRB_LINK:
		if (!pointer_valid(parameter, 16))
			return false;
		if (t->toggle)
			control |= TRB_TC;
		break;
	case HES_TRB_DISABLE_SLOT:
		if (!t->slot || parameter)
			return false;
		break;
	case HES_TRB_STATUS:
	case HES_TRB_ENABLE_SLOT:
	case HES_TRB_NOOP_COMMAND:
		if (parameter)
			return false;
		break;
	case HES_TRB_ADDRESS_DEVICE:
	case HES_TRB_CONFIGURE_ENDPOINT:
	case HES_TRB_EVALUATE_CONTEXT:
		if (!t->slot || !pointer_valid(parameter, 64))
			return false;
		break;
	case HES_TRB_TRANSFER_EVENT:
		if (!t->slot || !t->endpoint || t->length > 0xffffffu ||
		    (!t->event_data && !pointer_valid(parameter, 16)))
			return false;
		if (t->event_data)
			control |= TRB_ED;
		break;
	case HES_TRB_COMMAND_COMPLETION:
		if (!pointer_valid(parameter, 16))
			return false;
		break;
	case HES_TRB_PORT_CHANGE:
		if (!t->port || parameter)
			return false;
		parameter = t->port << 24;
		break;
	default:
		return false;
	}
	w[0] = (uint32_t)parameter;
	w[1] = (uint32_t)(parameter >> 32);
	w[2] = t->length | (t->completion << 24);
	w[3] = control;
	return true;
}

bool hes_trb_encode(const struct hes_trb *trb, uint8_t *dst, size_t capacity)
{
	uint32_t words[4];
	if (!trb || !dst || capacity < HES_TRB_BYTES || !pack_trb(trb, words))
		return false;
	for (unsigned i = 0; i < 4; ++i)
		put_le32(dst + 4u * i, words[i]);
	return true;
}

bool hes_trb_decode(const uint8_t *src, size_t bytes, struct hes_trb *out)
{
	if (!src || !out || bytes != HES_TRB_BYTES)
		return false;
	uint32_t w[4], check[4];
	for (unsigned i = 0; i < 4; ++i)
		w[i] = get_le32(src + 4u * i);
	uint32_t ctl = w[3];
	struct hes_trb t = {
		.type = (enum hes_trb_type)((ctl >> 10) & 63u),
		.parameter = ((uint64_t)w[1] << 32) | w[0],
		.length = w[2] & 0xffffffu, .completion = w[2] >> 24,
		.slot = ctl >> 24, .cycle = (ctl & TRB_CYCLE) != 0,
		.ioc = (ctl & TRB_IOC) != 0
	};
	if (t.type == HES_TRB_TRANSFER_EVENT) {
		t.endpoint = (ctl >> 16) & 31u;
		t.event_data = (ctl & TRB_ED) != 0;
	} else if (t.type == HES_TRB_PORT_CHANGE) {
		t.port = w[0] >> 24;
		t.parameter = 0;
	} else {
		t.toggle = (ctl & TRB_TC) != 0;
		t.isp = (ctl & TRB_ISP) != 0;
		if (t.type != HES_TRB_SETUP)
			t.in = (ctl & TRB_DIR) != 0;
	}

	/* Canonical encoding checks reserved bits, supported flags and Setup
	 * TRT/IDT against the immediate packet without a second validation table. */
	if (!pack_trb(&t, check))
		return false;
	for (unsigned i = 0; i < 4; ++i)
		if (check[i] != w[i])
			return false;
	*out = t;
	return true;
}

size_t hes_control_td(const uint8_t *setup, size_t bytes, uint64_t buffer,
                      size_t buffer_bytes, struct hes_trb *out, size_t capacity)
{
	if (!setup || bytes != 8 || !out)
		return 0;
	uint64_t packet = get_le32(setup) | (uint64_t)get_le32(setup + 4) << 32;
	uint32_t length = (uint32_t)(packet >> 48);
	bool in = (packet & 0x80u) != 0;
	size_t count = length ? 3u : 2u;
	if (capacity < count || buffer_bytes < length || !buffer_valid(buffer, length))
		return 0;
	out[0] = (struct hes_trb){ .type = HES_TRB_SETUP, .length = 8, .parameter = packet };
	if (length)
		out[1] = (struct hes_trb){ .type = HES_TRB_DATA, .parameter = buffer,
		                         .length = length, .in = in, .isp = in };
	out[count - 1] = (struct hes_trb){ .type = HES_TRB_STATUS, .in = !length || !in,
	                                  .ioc = true };
	return count;
}

static bool segment_valid(enum hes_ring_kind kind, uint64_t base, uint32_t count)
{
	return (kind == HES_RING_PRODUCER || kind == HES_RING_EVENT) &&
	       count >= 16u && count <= 4096u && pointer_valid(base, 64) &&
	       buffer_valid(base, count * HES_TRB_BYTES);
}

bool hes_ring_init(struct hes_ring *ring, enum hes_ring_kind kind,
                   uint64_t base, uint32_t count)
{
	if (!ring || !segment_valid(kind, base, count))
		return false;
	*ring = (struct hes_ring){ .kind = kind, .base = base, .count = count, .cycle = true };
	return true;
}

bool hes_ring_advance(struct hes_ring *ring, struct hes_trb *link)
{
	if (!ring || !segment_valid(ring->kind, ring->base, ring->count))
		return false;
	bool producer = ring->kind == HES_RING_PRODUCER;
	uint32_t limit = ring->count - (producer ? 1u : 0u);
	if (ring->index >= limit || (producer && !link))
		return false;
	if (link)
		*link = (struct hes_trb){0};
	if (++ring->index == limit) {
		if (producer)
			*link = (struct hes_trb){ .type = HES_TRB_LINK, .parameter = ring->base,
			                         .toggle = true, .cycle = ring->cycle };
		ring->index = 0;
		ring->cycle = !ring->cycle;
	}
	return true;
}

static enum hes_usb_role partner_role(uint32_t partner)
{
	switch (partner) {
	case 1: /* partner DFP */
		return HES_ROLE_DEVICE;
	case 2: /* partner UFP */
	case 4: /* powered cable and UFP */
		return HES_ROLE_HOST;
	default:
		return HES_ROLE_NONE;
	}
}

bool hes_ucsi_status_decode(const uint8_t *payload, size_t bytes, struct hes_ucsi_status *out)
{
	if (!payload || bytes < 4 || !out)
		return false;
	uint32_t bits = get_le32(payload);
	struct hes_ucsi_status s = {
		.connected = (bits & (1u << 19)) != 0,
		.source = (bits & (1u << 20)) != 0,
		.power_mode = (bits >> 16) & 7u, .partner = bits >> 29
	};
	if (s.power_mode > 5 || s.partner == 7)
		return false;
	if (s.connected && (bits & (1u << 21)))
		s.role = partner_role(s.partner);
	*out = s;
	return true;
}

static enum hes_typec_phase desired_phase(const struct hes_typec_sample *s)
{
	const struct hes_ucsi_status *u = &s->status;
	if (!s->fresh || s->fault || !u->connected || !u->power_mode || u->power_mode > 5 ||
	    u->role != partner_role(u->partner) ||
	    (s->orientation != HES_CC1 && s->orientation != HES_CC2))
		return HES_TC_IDLE;
	if (u->role == HES_ROLE_DEVICE && !u->source && s->vbus == HES_VBUS_EXTERNAL)
		return HES_TC_DEVICE;
	if (u->role != HES_ROLE_HOST)
		return HES_TC_IDLE;
	if (!u->source) {
		/* PD data host / power sink, e.g. a powered dock. */
		return (u->power_mode == 3 && s->vbus == HES_VBUS_EXTERNAL)
		       ? HES_TC_HOST_SINK : HES_TC_IDLE;
	}
	if (!s->source_authorized)
		return HES_TC_IDLE;
	if (s->vbus == HES_VBUS_LOCAL)
		return HES_TC_HOST_SOURCE;
	return s->vbus == HES_VBUS_SAFE0 ? HES_TC_REQUEST_SOURCE : HES_TC_IDLE;
}

bool hes_typec_step(struct hes_typec_state *state, const struct hes_typec_sample *sample)
{
	if (!state)
		return false;
	if (!sample || (unsigned)state->phase > HES_TC_QUIESCE) {
		*state = (struct hes_typec_state){ .phase = HES_TC_QUIESCE };
		return false;
	}
	enum hes_typec_phase want = desired_phase(sample);
	bool local = sample->vbus == HES_VBUS_LOCAL;
	switch (state->phase) {
	case HES_TC_QUIESCE:
		/* stopped includes release of the source path, even for a failed
		 * request. Do not grant a new role on the acknowledgement sample. */
		if (sample->stopped && sample->fresh && !sample->fault &&
		    (sample->vbus == HES_VBUS_SAFE0 || sample->vbus == HES_VBUS_EXTERNAL))
			*state = (struct hes_typec_state){0};
		break;
	case HES_TC_IDLE:
		if (!sample->stopped || (local && want != HES_TC_HOST_SOURCE))
			want = HES_TC_QUIESCE;
		state->phase = want;
		state->orientation = want == HES_TC_IDLE || want == HES_TC_QUIESCE
		                     ? HES_CC_UNKNOWN : sample->orientation;
		break;
	default:
		if (state->orientation == sample->orientation &&
		    (state->phase == want || (state->phase == HES_TC_REQUEST_SOURCE &&
		                              want == HES_TC_HOST_SOURCE))) {
			state->phase = want;
		} else {
			*state = (struct hes_typec_state){ .phase = HES_TC_QUIESCE };
		}
		break;
	}
	return true;
}

bool hes_usb_smmu_plan(uint32_t cr0, uint32_t id0, uint32_t id1, uint32_t id2,
                       const uint32_t *smrs, const uint32_t *s2crs, size_t stream_count,
                       const uint32_t *cb_sctlrs, size_t bank_count,
                       struct hes_usb_smmu_plan *out)
{
	return hes_usb_smmu_plan_excluding(cr0, id0, id1, id2, smrs, s2crs, stream_count,
	                                  cb_sctlrs, bank_count, NULL, out);
}

bool hes_usb_smmu_plan_excluding(uint32_t cr0, uint32_t id0, uint32_t id1, uint32_t id2,
                       const uint32_t *smrs, const uint32_t *s2crs, size_t stream_count,
                       const uint32_t *cb_sctlrs, size_t bank_count,
                       const struct hes_apps_smmu_resources *held, struct hes_usb_smmu_plan *out)
{
	if (!out || !smrs || !s2crs || !cb_sctlrs)
		return false;
	/* This existing USB context uses ASID zero. Never borrow another lease. */
	if (held && (held->asids[0] & 1U)) return false;
	const uint32_t streams = id0 & 0xffu;
	const uint32_t banks = id1 & 0xffu;
	const uint32_t stage2 = (id1 >> 16) & 0xffu;
	const uint32_t pages = 2u << ((id1 >> 28) & 7u);
	if (id0 == UINT32_MAX || id1 == UINT32_MAX || id2 == UINT32_MAX ||
	    (cr0 & 9u) != 0u || !(id0 & (1u << 27)) || !(id0 & (1u << 30)) ||
	    (id1 & (1u << 31)) != 0u || !(id2 & (1u << 12)) ||
	    !streams || streams > 128u || streams > stream_count ||
	    banks < 4u || banks > 128u || banks > bank_count ||
	    stage2 >= banks || pages > 128u || banks > pages ||
	    (uint64_t)(pages + banks) * 4096ULL > HES_USB_SMMU_BYTES)
		return false;

	const bool extended = (id0 & (1u << 8)) && (cr0 & (1u << 3));
	const uint32_t mask_bits = extended ? 0xffffu : 0x7fffu;
	uint64_t used[2] = {held ? held->banks[0] : 0, held ? held->banks[1] : 0};
	uint32_t matches = 0u;
	uint32_t match_slot = UINT32_MAX;
	uint32_t match_mask = 0u;
	uint32_t match_s2cr = 0u;
	uint32_t free_slot = UINT32_MAX;

	for (uint32_t i = 0; i < streams; ++i) {
		const uint32_t smr = smrs[i];
		const uint32_t s2cr = s2crs[i];
		const bool valid = extended ? ((s2cr & (1u << 10)) != 0u) : ((smr & (1u << 31)) != 0u);
		if (!valid) {
			if (free_slot == UINT32_MAX && (!held || !((held->streams[i / 64] >> (i % 64)) & 1U)))
				free_slot = i;
			continue;
		}
		const uint32_t mask = (smr >> 16) & mask_bits;
		if (((smr ^ HES_USB_SID) & 0xffffu & ~mask) == 0u) {
			if (held && ((held->streams[i / 64] >> (i % 64)) & 1U)) return false;
			++matches;
			match_slot = i;
			match_mask = mask;
			match_s2cr = s2cr;
			continue;
		}
		if (((s2cr >> 16) & 3u) == 0u) {
			const uint32_t b = s2cr & 0xffu;
			if (b < 128u)
				used[b / 64u] |= (1ULL << (b % 64u));
		}
	}

	if (matches > 1u || (matches == 1u && match_mask != 0u))
		return false;

	uint32_t chosen_slot = UINT32_MAX;
	uint32_t chosen_bank = UINT32_MAX;
	bool reuse_slot = false;
	if (matches == 1u) {
		chosen_slot = match_slot;
		reuse_slot = true;
		if (((match_s2cr >> 16) & 3u) == 0u) {
			const uint32_t eb = match_s2cr & 0xffu;
			if (eb >= stage2 && eb < banks && !(used[eb / 64u] & (1ULL << (eb % 64u))))
				chosen_bank = eb;
		}
	} else {
		if (free_slot == UINT32_MAX)
			return false;
		chosen_slot = free_slot;
	}

	if (chosen_bank == UINT32_MAX) {
		/* Stay below the top two banks (DPU owns bank 79 on 81-bank SM8850P). */
		const uint32_t ceil_bank = banks - 2u;
		for (uint32_t b = ceil_bank; b-- > stage2;) {
			if (used[b / 64u] & (1ULL << (b % 64u)))
				continue;
			if ((cb_sctlrs[b] & 1u) != 0u)
				continue;
			chosen_bank = b;
			break;
		}
	}
	if (chosen_bank == UINT32_MAX)
		return false;

	*out = (struct hes_usb_smmu_plan){
		.slot = chosen_slot,
		.bank = chosen_bank,
		.pages = pages,
		.oas = (id2 >> 4) & 7u,
		.reuse_slot = reuse_slot
	};
	return true;
}

bool hes_usb_smmu_build_l1_identity(uint64_t *l1_entries, size_t count)
{
	if (!l1_entries || count < 64u)
		return false;
	l1_entries[0] = 0ULL;
	l1_entries[1] = 0ULL;
	/* T0SZ=28 (64 GiB L1 walk): 1 GiB blocks for DRAM >= 2 GiB, AF|ISH|AP_RW|Attr0(WB)|Block. */
	for (uint64_t i = 2ULL; i < 64ULL; ++i)
		l1_entries[i] = (i << 30) | (1ULL << 10) | (3ULL << 8) | (1ULL << 6) | 1ULL;
	return true;
}

uint32_t hes_xhci_u3_suspend_guard(uint32_t portsc_old, uint32_t write_val)
{
	const bool active_conn = (portsc_old & (HES_PORT_CCS | HES_PORT_PED)) == (HES_PORT_CCS | HES_PORT_PED);
	const bool req_u3 = (write_val & HES_PORT_PP) != 0u &&
	                    (write_val & HES_PORT_LWS) != 0u &&
	                    (((write_val >> 5) & 0xfu) == 3u);
	if (active_conn && req_u3)
		return write_val & ~HES_PORT_LWS;
	return write_val;
}

uint32_t hes_dwc3_host_gctl1(uint32_t gctl1, const struct hes_dwc3_version *ver)
{
	gctl1 |= HES_GCTL1_L1_SUSPEND_THRLD | HES_GCTL1_PARK_DIS_HS | HES_GCTL1_PARK_DIS_SS;
	if (ver && ver->ip == HES_DWC3_USB31 && ver->revision >= 0x3137302au && ver->revision != UINT32_MAX)
		gctl1 = (gctl1 & ~HES_GCTL1_EL23_GAP_MASK) | HES_GCTL1_EL23_GAP_1;
	return gctl1;
}

size_t hes_usb_repeater_host_seq(struct hes_usb_reg_pair *out, size_t cap)
{
	/* Verified against live HES-W00 fdt.dtb eusb2-repeater@fd00 host-param-override-seq. */
	static const struct hes_usb_reg_pair seq[] = {
		{ HES_REPEATER_REG_EN_CTL1,    HES_REPEATER_EN_BIT },
		{ 0x50u, 0x01u },
		{ 0x51u, 0x09u },
		{ 0x52u, 0x05u },
		{ 0x53u, 0x06u },
		{ 0x54u, 0x03u },
		{ 0x55u, 0x03u },
		{ 0x56u, 0x00u },
		{ 0x57u, 0x07u },
		{ 0x58u, 0x02u },
		{ 0x59u, 0x03u },
		{ HES_REPEATER_REG_FORCE_EN5,  HES_REPEATER_CLK19P2_BIT },
		{ HES_REPEATER_REG_FORCE_VAL5, HES_REPEATER_CLK19P2_BIT },
	};
	const size_t n = sizeof(seq) / sizeof(seq[0]);
	if (!out || cap < n)
		return 0u;
	for (size_t i = 0; i < n; ++i)
		out[i] = seq[i];
	return n;
}

enum hes_vbus hes_usb_derive_vbus(const struct hes_ucsi_status *ucsi,
                                  bool battmgr_valid, bool battmgr_usb_online,
                                  uint32_t battmgr_usb_mv)
{
	if (!ucsi)
		return HES_VBUS_UNKNOWN;
	if (ucsi->connected && ucsi->source)
		return HES_VBUS_LOCAL;
	if (ucsi->connected && !ucsi->source) {
		if (battmgr_valid)
			return (battmgr_usb_online && battmgr_usb_mv >= 4000u)
			       ? HES_VBUS_EXTERNAL : HES_VBUS_SAFE0;
		return ucsi->power_mode >= 1u ? HES_VBUS_EXTERNAL : HES_VBUS_UNKNOWN;
	}
	if (battmgr_valid && battmgr_usb_online && battmgr_usb_mv >= 4000u)
		return HES_VBUS_EXTERNAL;
	return HES_VBUS_SAFE0;
}
