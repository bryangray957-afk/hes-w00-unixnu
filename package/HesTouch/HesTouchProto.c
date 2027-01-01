/* SPDX-License-Identifier: BSD-2-Clause-Patent */
/* THESCI1500 wire records, input reports and hardware-independent policy. */
#include "HesTouchProto.h"

#include <string.h>

/* The SPI address is big endian. The records can be unaligned and are LE. */
static uint16_t
get16(const uint8_t *p)
{
	return (uint16_t)(p[0] | ((uint32_t)p[1] << 8));
}

static uint32_t
get32(const uint8_t *p)
{
	return get16(p) | ((uint32_t)get16(p + 2) << 16);
}

static void
put16(uint8_t *p, uint16_t value)
{
	p[0] = (uint8_t)value;
	p[1] = (uint8_t)(value >> 8);
}

static uint16_t
byte_sum(const uint8_t *p, size_t n)
{
	uint32_t sum = 0;
	for (size_t i = 0; i < n; ++i)
		sum += p[i];
	return (uint16_t)sum;
}

static void
spi_prefix(uint8_t *tx, uint8_t command, uint32_t address)
{
	tx[0] = command;
	tx[1] = (uint8_t)(address >> 24);
	tx[2] = (uint8_t)(address >> 16);
	tx[3] = (uint8_t)(address >> 8);
	tx[4] = (uint8_t)address;
}

unsigned
hes_touch_build_read(uint8_t *tx, size_t cap, uint32_t address, unsigned bytes)
{
	if (!tx || !address || !bytes || bytes > HES_TOUCH_FRAME_MAX ||
	    bytes - 1U > UINT32_MAX - address || cap < HES_TOUCH_READ_OVERHEAD + bytes)
		return 0;
	spi_prefix(tx, 0xf1, address);
	memset(tx + 5, 0xff, 3U + bytes);
	return HES_TOUCH_READ_OVERHEAD + bytes;
}

unsigned
hes_touch_build_write(uint8_t *tx, size_t cap, uint32_t address,
                      const uint8_t mailbox[HES_TOUCH_MAILBOX_BYTES])
{
	const unsigned size = HES_TOUCH_WRITE_OVERHEAD + HES_TOUCH_MAILBOX_BYTES;
	if (!tx || !mailbox || !address || cap < size ||
	    HES_TOUCH_MAILBOX_BYTES - 1U > UINT32_MAX - address)
		return 0;
	memmove(tx + HES_TOUCH_WRITE_OVERHEAD, mailbox, HES_TOUCH_MAILBOX_BYTES);
	spi_prefix(tx, 0xf0, address);
	return size;
}

enum hes_touch_version_status
hes_touch_parse_version(const uint8_t record[HES_TOUCH_VERSION_BYTES], struct hes_touch_version *out)
{
	if (!record || !out)
		return HES_TOUCH_VERSION_BAD_SUM;
	const unsigned end = HES_TOUCH_VERSION_BYTES - 2U;
	uint16_t sum = byte_sum(record, end);
	uint16_t stored = get16(record + end);
	if (sum == 0 && stored == 0)
		return HES_TOUCH_VERSION_ALL_ZERO;
	if (sum == end * UINT8_MAX && stored == UINT16_MAX)
		return HES_TOUCH_VERSION_ALL_ONES;
	if (sum != stored)
		return HES_TOUCH_VERSION_BAD_SUM;

	out->variant = record[6];
	out->frame_address = record[6] == 2 ? HES_TOUCH_ADDR_FRAME_ALT : HES_TOUCH_ADDR_FRAME;
	out->command_address = record[6] == 2 ? HES_TOUCH_ADDR_COMMAND_ALT : HES_TOUCH_ADDR_COMMAND;
	return HES_TOUCH_VERSION_OK;
}

unsigned
hes_touch_info_length(const uint8_t *data, size_t bytes)
{
	if (!data || bytes < 2)
		return 0;
	unsigned length = get16(data);
	return length >= HES_TOUCH_INFO_MIN && length <= HES_TOUCH_INFO_MAX ? length : 0;
}

bool
hes_touch_info_valid(const uint8_t *data, size_t bytes)
{
	return bytes >= HES_TOUCH_INFO_MIN && hes_touch_info_length(data, bytes) == bytes &&
	       byte_sum(data, bytes - 2) == get16(data + bytes - 2);
}

bool
hes_touch_info_has_address(const uint8_t *data, size_t bytes, uint32_t address)
{
	if (!address || !hes_touch_info_valid(data, bytes))
		return false;
	/* Look for a caller-supplied register in either packed info layout. */
	for (size_t i = 2; i + 4 <= bytes - 2; ++i) {
		if (get32(data + i) == address)
			return true;
	}
	return false;
}

uint8_t
hes_touch_op_value(uint8_t op)
{
	return op == HES_TOUCH_OP_SCAN ? 0 : 1;
}

void
hes_touch_build_mailbox(uint8_t mailbox[HES_TOUCH_MAILBOX_BYTES], uint8_t op, uint8_t value)
{
	memset(mailbox, 0, HES_TOUCH_MAILBOX_BYTES);
	mailbox[2] = 8;
	mailbox[3] = op;
	mailbox[4] = value;
	mailbox[8] = (uint8_t)(8U + op + value);
}

enum hes_touch_ack
hes_touch_check_ack(const uint8_t reply[HES_TOUCH_MAILBOX_BYTES], uint8_t op, uint8_t value)
{
	if (!reply)
		return HES_TOUCH_ACK_REFUSED;
	switch (reply[1]) {
	case 0:
		return HES_TOUCH_ACK_PENDING;
	case 2:
		return HES_TOUCH_ACK_BUSY;
	case 0x80:
		if (reply[3] == op && reply[4] == value)
			return HES_TOUCH_ACK_OK;
		break;
	}
	return HES_TOUCH_ACK_REFUSED;
}

bool
hes_touch_parse_header(const uint8_t *data, size_t bytes, struct hes_touch_header *out)
{
	if (!data || !out || bytes < HES_TOUCH_HEADER_BYTES)
		return false;
	uint16_t length = get16(data + 3);
	uint16_t next = get16(data + 5);
	if (length < HES_TOUCH_FRAME_MIN || length > HES_TOUCH_FRAME_MAX || (length & 1U) ||
	    next < HES_TOUCH_FRAME_MIN || next > HES_TOUCH_FRAME_MAX ||
	    byte_sum(data, 14) != get16(data + 14))
		return false;
	*out = (struct hes_touch_header){ length, next, data[10] };
	return true;
}

bool
hes_touch_parse_frame(const uint8_t *data, size_t bytes, struct hes_touch_frame *out)
{
	struct hes_touch_frame frame = { 0 };
	if (!out || bytes > HES_TOUCH_FRAME_MAX ||
	    !hes_touch_parse_header(data, bytes, &frame.header) || bytes < frame.header.length)
		return false;
	size_t end = frame.header.length - 4U;
	uint32_t sum = 0;
	for (size_t i = 0; i < end; i += 2)
		sum += get16(data + i);
	if (sum != get32(data + end))
		return false;

	/* Only expose the final pair of views after checking all block boundaries. */
	size_t pos = HES_TOUCH_HEADER_BYTES;
	for (unsigned i = 0; i < frame.header.blocks; ++i) {
		if (end - pos < 4)
			return false;
		unsigned size = get16(data + pos);
		unsigned id = get16(data + pos + 2);
		if (size < 4 || size > end - pos)
			return false;
		if (id == 10 || id == 11) {
			if (size < HES_TOUCH_MUTUAL_OFFSET + 2U * HES_TOUCH_CELLS)
				return false;
			frame.mutual = data + pos + HES_TOUCH_MUTUAL_OFFSET;
			frame.mutual_bank = id & 1U;
		} else if (id == 20 || id == 21) {
			if (size < HES_TOUCH_SELF_OFFSET + 2U * HES_TOUCH_SELF_LINES)
				return false;
			frame.self = data + pos + HES_TOUCH_SELF_OFFSET;
			frame.self_bank = id & 1U;
		}
		pos += size;
	}
	*out = frame;
	return true;
}

void
hes_touch_map_init(struct hes_touch_map *m, uint32_t tb_land, uint32_t fb_gpu, uint32_t orient)
{
	m->land = fb_gpu == 1 && (tb_land == 1 || tb_land == 3) ? (uint8_t)tb_land : 0;
	m->orient = orient & 7U;
}

uint16_t
hes_touch_map_x_max(const struct hes_touch_map *m)
{
	return m->land ? HES_TOUCH_Y_MAX : HES_TOUCH_X_MAX;
}

uint16_t
hes_touch_map_y_max(const struct hes_touch_map *m)
{
	return m->land ? HES_TOUCH_X_MAX : HES_TOUCH_Y_MAX;
}

void
hes_touch_map_point(const struct hes_touch_map *m, uint16_t px, uint16_t py,
                    uint16_t *x, uint16_t *y)
{
	uint32_t u = px > HES_TOUCH_X_MAX ? HES_TOUCH_X_MAX : px;
	uint32_t v = py > HES_TOUCH_Y_MAX ? HES_TOUCH_Y_MAX : py;
	/* Sensor corrections stay in the panel coordinate space, even on swap. */
	if (m->orient & 4U) {
		uint32_t old_u = u;
		u = v * HES_TOUCH_X_MAX / HES_TOUCH_Y_MAX;
		v = old_u * HES_TOUCH_Y_MAX / HES_TOUCH_X_MAX;
	}
	if (m->orient & 1U)
		u = HES_TOUCH_X_MAX - u;
	if (m->orient & 2U)
		v = HES_TOUCH_Y_MAX - v;

	if (m->land == 1) {
		*x = (uint16_t)(HES_TOUCH_Y_MAX - v);
		*y = (uint16_t)u;
	} else if (m->land == 3) {
		*x = (uint16_t)v;
		*y = (uint16_t)(HES_TOUCH_X_MAX - u);
	} else {
		*x = (uint16_t)u;
		*y = (uint16_t)v;
	}
}

bool
hes_touch_contacts_valid(const struct hes_touch_contacts *c)
{
	if (!c || c->count > HES_TOUCH_CONTACTS)
		return false;
	unsigned seen = 0;
	for (unsigned i = 0; i < c->count; ++i) {
		const struct hes_touch_contact *p = &c->contact[i];
		if (p->id >= HES_TOUCH_CONTACTS || (seen & (1U << p->id)) ||
		    p->x > HES_TOUCH_Y_MAX || p->y > HES_TOUCH_Y_MAX ||
		    (p->x > HES_TOUCH_X_MAX && p->y > HES_TOUCH_X_MAX))
			return false;
		seen |= 1U << p->id;
	}
	return true;
}

bool
hes_touch_prepare_packet(const struct hes_touch_contacts *previous,
                         const struct hes_touch_contacts *current,
                         struct hes_touch_contacts *next, struct hes_touch_packet *packet)
{
	if (!next || !packet || !hes_touch_contacts_valid(previous) || !hes_touch_contacts_valid(current))
		return false;
	/* Live IDs and disappearing IDs are disjoint subsets of the same ten
	 * IDs. Thus every lift fits, including a full ten-finger cancellation. */
	unsigned live_ids = 0;
	packet->live = current->count;
	packet->lifts = 0;
	for (unsigned i = 0; i < current->count; ++i) {
		packet->entry[i] = current->contact[i];
		live_ids |= 1U << current->contact[i].id;
	}
	for (unsigned i = 0; i < previous->count; ++i) {
		if (!(live_ids & (1U << previous->contact[i].id)))
			packet->entry[packet->live + packet->lifts++] = previous->contact[i];
	}
	*next = *current;
	return true;
}

_Static_assert(HES_TOUCH_REPORT_BYTES == 4U + 6U * HES_TOUCH_CONTACTS, "HID report size");

void
hes_touch_encode_report(const struct hes_touch_packet *packet, uint16_t scan_time,
                        uint8_t report[HES_TOUCH_REPORT_BYTES])
{
	memset(report, 0, HES_TOUCH_REPORT_BYTES);
	if (!packet || packet->live > HES_TOUCH_CONTACTS ||
	    packet->lifts > HES_TOUCH_CONTACTS - packet->live)
		return;
	unsigned count = packet->live + packet->lifts;
	report[0] = HES_TOUCH_REPORT_ID;
	for (unsigned i = 0; i < count; ++i) {
		const struct hes_touch_contact *p = &packet->entry[i];
		uint8_t *slot = report + 1 + 6 * i;
		slot[0] = i < packet->live ? HES_TOUCH_FLAGS_DOWN : HES_TOUCH_FLAGS_LIFT;
		slot[1] = (uint8_t)(p->id + 1U);
		put16(slot + 2, p->x);
		put16(slot + 4, p->y);
	}
	report[HES_TOUCH_REPORT_BYTES - 3] = (uint8_t)count;
	put16(report + HES_TOUCH_REPORT_BYTES - 2, scan_time);
}

size_t
hes_touch_build_descriptor(uint8_t *out, size_t cap, uint32_t x_max, uint32_t y_max)
{
	static const uint8_t head[] = {
		0x05, 0x0d, 0x09, 0x04, 0xa1, 1, /* Digitizers, Touch Screen */
		0x85, HES_TOUCH_REPORT_ID, 0x15, 0
	};
	const uint8_t finger[] = {
		0x09, 0x22, 0xa1, 2,             /* Finger, logical collection */
		0x25, 1, 0x75, 1, 0x95, 3,
		0x09, 0x42, 0x09, 0x32, 0x09, 0x47, 0x81, 2, /* tip, range, confidence */
		0x75, 5, 0x95, 1, 0x81, 3,       /* five padding bits */
		0x09, 0x51, 0x25, HES_TOUCH_CONTACTS, 0x75, 8, 0x81, 2,
		0x05, 1, 0x75, 16,               /* Generic Desktop, 16-bit axes */
		0x09, 0x30, 0x27, (uint8_t)x_max, (uint8_t)(x_max >> 8), 0, 0, 0x81, 2,
		0x09, 0x31, 0x27, (uint8_t)y_max, (uint8_t)(y_max >> 8), 0, 0, 0x81, 2,
		0x05, 0x0d, 0xc0
	};
	static const uint8_t tail[] = {
		0x09, 0x54, 0x25, HES_TOUCH_CONTACTS, 0x75, 8, 0x81, 2, /* contact count */
		0x09, 0x56, 0x27, 0xff, 0xff, 0, 0, /* scan time, 100 us units */
		0x55, 0x0c, 0x66, 1, 0x10, 0x75, 16, 0x81, 2, 0xc0
	};
	const size_t size = sizeof(head) + HES_TOUCH_CONTACTS * sizeof(finger) + sizeof(tail);
	if (!out || cap < size || !x_max || !y_max || x_max > UINT16_MAX || y_max > UINT16_MAX)
		return 0;
	memcpy(out, head, sizeof(head));
	for (unsigned i = 0; i < HES_TOUCH_CONTACTS; ++i)
		memcpy(out + sizeof(head) + i * sizeof(finger), finger, sizeof(finger));
	memcpy(out + size - sizeof(tail), tail, sizeof(tail));
	return size;
}

bool
hes_touch_gate_set_dark(struct hes_touch_gate *g, bool dark)
{
	if (dark == g->dark)
		return false;
	g->dark = dark;
	g->quiet = 0;
	if (dark && g->down) {
		/* A cancelled lit gesture must not immediately undo the blank. */
		g->swallow = true;
		g->woke = true;
	}
	return dark;
}

void
hes_touch_gate_idle(struct hes_touch_gate *g)
{
	*g = (struct hes_touch_gate){ .dark = g->dark };
}

enum hes_touch_gate_action
hes_touch_gate_frame(struct hes_touch_gate *g, bool present, bool confirmed,
                     bool settled, bool wake_enabled)
{
	if (!present && !confirmed) {
		bool publish = !g->dark && !g->swallow && (g->down || settled);
		if (g->quiet < HES_TOUCH_GATE_LIFT_FRAMES)
			++g->quiet;
		if (g->quiet == HES_TOUCH_GATE_LIFT_FRAMES) {
			g->down = false;
			g->swallow = false;
			g->woke = false;
		}
		/* Publish the first empty lit scan so HID lifts are never delayed. */
		return publish ? HES_TOUCH_GATE_PUBLISH : HES_TOUCH_GATE_SWALLOW;
	}

	if (!g->down) {
		/* The tracker resets its quiet count on this very first raw scan.
		 * Remember the preceding quiet interval through confirmation. */
		g->swallow = g->dark || (!settled && g->quiet < HES_TOUCH_GATE_LIFT_FRAMES);
		g->down = true;
	}
	g->quiet = 0;
	if (g->dark && confirmed && wake_enabled && !g->woke) {
		g->woke = true;
		return HES_TOUCH_GATE_WAKE;
	}
	return g->dark || g->swallow ? HES_TOUCH_GATE_SWALLOW : HES_TOUCH_GATE_PUBLISH;
}

uint32_t
hes_touch_dfs_rate(uint32_t cfg, uint32_t m, uint32_t n)
{
	uint64_t hz;
	switch ((cfg >> 8) & 7U) {
	case 0: hz = 19200000; break;
	case 1: hz = 600000000; break;
	case 6: hz = 300000000; break;
	default: return 0;
	}
	unsigned div = cfg & 31U;
	if (div)
		hz = hz * 2 / (div + 1U);
	if (cfg & 0x3000U) {
		/* The RCG stores the complemented difference N - M. */
		m &= UINT16_MAX;
		if (!m)
			return 0;
		n = m + (~n & UINT16_MAX);
		hz = hz * m / n;
	}
	return (uint32_t)hz;
}

bool
hes_touch_pick_clock(const uint32_t rates[HES_TOUCH_DFS_LEVELS], unsigned oversampling,
                     uint32_t max_hz, struct hes_touch_clock *out)
{
	if (!rates || !out || !max_hz || (oversampling != 1 && oversampling != 2))
		return false;
	if (max_hz > HES_TOUCH_SPI_MAX_HZ)
		max_hz = HES_TOUCH_SPI_MAX_HZ;
	struct hes_touch_clock best = { 0 };
	uint32_t limit = max_hz * oversampling;
	for (unsigned i = 0; i < HES_TOUCH_DFS_LEVELS; ++i) {
		if (!rates[i])
			continue;
		uint32_t div = 1U + (rates[i] - 1U) / limit;
		uint32_t hz = rates[i] / div / oversampling;
		if (hz > best.actual_hz)
			best = (struct hes_touch_clock){ i, rates[i], hz };
	}
	if (!best.actual_hz)
		return false;
	*out = best;
	return true;
}

enum hes_touch_dma_verdict
hes_touch_dma_judge(const struct hes_touch_dma_result *r, unsigned *consecutive_faults)
{
	if (!r || !consecutive_faults || !r->context_ok || !r->engine_idle ||
	    !r->wanted || r->wanted > HES_TOUCH_WIRE_MAX || r->moved > r->wanted ||
	    (r->status != HES_TOUCH_DMA_STATUS_OK && r->status != HES_TOUCH_DMA_STATUS_TIMEOUT))
		return HES_TOUCH_DMA_HALT;
	if (r->status == HES_TOUCH_DMA_STATUS_OK && r->moved == r->wanted) {
		*consecutive_faults = 0;
		return HES_TOUCH_DMA_GOOD;
	}
	/* Only an idle timeout or short RX with a healthy domain can be retried. */
	if (*consecutive_faults < HES_TOUCH_DMA_MAX_FAULTS)
		++*consecutive_faults;
	return *consecutive_faults < HES_TOUCH_DMA_MAX_FAULTS ? HES_TOUCH_DMA_RECOVER : HES_TOUCH_DMA_HALT;
}

enum hes_touch_smmu_refusal
hes_touch_smmu_geometry(uint32_t cr0, uint32_t id0, uint32_t id1, uint32_t id2,
                        struct hes_touch_smmu_geometry *out)
{
	if (cr0 & 1U)
		return HES_TOUCH_SMMU_DISABLED;
	/* Non-extended stream matching, stage 1, 4 KiB register and table pages. */
	if ((cr0 & 8U) || (id0 & 0x48000000U) != 0x48000000U ||
	    (id1 & 0x80000000U) || !(id2 & 0x1000U))
		return HES_TOUCH_SMMU_UNSUPPORTED;
	for (unsigned shift = 0; shift <= 8; shift += 4) {
		if (((id2 >> shift) & 15U) > 5)
			return HES_TOUCH_SMMU_UNSUPPORTED;
	}
	struct hes_touch_smmu_geometry geo = {
		.streams = id0 & 0xffU,
		.banks = id1 & 0xffU,
		.first_bank = (id1 >> 16) & 0xffU,
		.global_pages = 2U << ((id1 >> 28) & 7U)
	};
	if (!out || !geo.streams || geo.streams > HES_TOUCH_SMMU_MAX ||
	    !geo.banks || geo.banks > HES_TOUCH_SMMU_MAX || geo.banks > geo.global_pages ||
	    geo.first_bank > geo.banks || geo.global_pages * 8192U > HES_TOUCH_SMMU_SIZE)
		return HES_TOUCH_SMMU_GEOMETRY;
	*out = geo;
	return HES_TOUCH_SMMU_OK;
}

enum hes_touch_smmu_refusal
hes_touch_smmu_plan(const struct hes_touch_smmu_census *c, uint32_t sid, struct hes_touch_smmu_plan *out)
{
	return hes_touch_smmu_plan_excluding(c, sid, NULL, out);
}

enum hes_touch_smmu_refusal
hes_touch_smmu_plan_excluding(const struct hes_touch_smmu_census *c, uint32_t sid,
    const struct hes_apps_smmu_resources *held, struct hes_touch_smmu_plan *out)
{
	if (!c || !out || sid > 0x7fffU)
		return HES_TOUCH_SMMU_UNSUPPORTED;
	if (held && ((held->asids[HES_TOUCH_SMMU_ASID / 64] >> (HES_TOUCH_SMMU_ASID % 64)) & 1U))
		return HES_TOUCH_SMMU_HELD;
	struct hes_touch_smmu_geometry geo;
	enum hes_touch_smmu_refusal status = hes_touch_smmu_geometry(c->cr0, c->id0, c->id1, c->id2, &geo);
	if (status != HES_TOUCH_SMMU_OK)
		return status;

	bool reserved[HES_TOUCH_SMMU_MAX] = { false };
	uint32_t stream = geo.streams;
	bool reuse = false;
	for (uint32_t i = 0; i < geo.streams; ++i) {
		uint32_t smr = c->smr[i];
		if (!(smr & 0x80000000U)) {
			if (stream == geo.streams && (!held || !((held->streams[i / 64] >> (i % 64)) & 1U)))
				stream = i;
			continue;
		}
		uint32_t mask = (smr >> 16) & 0x7fffU;
		uint32_t type = (c->s2cr[i] >> 16) & 3U;
		uint32_t bank = c->s2cr[i] & 0xffU;
		if (type == 3 || (type == 0 && bank >= geo.banks))
			return HES_TOUCH_SMMU_AMBIGUOUS;
		if (((smr ^ sid) & 0x7fffU & ~mask) == 0) {
			/* An exact idle route may be redirected. Never take over a
			 * live domain, or change the route for another SID. */
			if (mask || reuse || (held && ((held->streams[i / 64] >> (i % 64)) & 1U)) ||
			    (type == 0 && (c->sctlr[bank] & 1U)))
				return HES_TOUCH_SMMU_AMBIGUOUS;
			stream = i;
			reuse = true;
		} else if (type == 0) {
			reserved[bank] = true;
		}
	}
	if (stream == geo.streams)
		return HES_TOUCH_SMMU_NO_STREAM;
	for (uint32_t i = geo.first_bank; i < geo.banks; ++i) {
		if (!reserved[i] && !(c->sctlr[i] & 1U) &&
		    (!held || !((held->banks[i / 64] >> (i % 64)) & 1U))) {
			*out = (struct hes_touch_smmu_plan){ i, stream, reuse };
			return HES_TOUCH_SMMU_OK;
		}
	}
	return HES_TOUCH_SMMU_NO_BANK;
}

bool
hes_touch_smmu_build_tables(uint64_t *tables[HES_TOUCH_TABLE_PAGES],
                            const uint64_t table_pa[HES_TOUCH_TABLE_PAGES],
                            const uint64_t tx_pa[HES_TOUCH_DMA_PAGES],
                            const uint64_t rx_pa[HES_TOUCH_DMA_PAGES])
{
	if (!tables || !table_pa || !tx_pa || !rx_pa)
		return false;
	/* Check all nine physical pages before changing any table. HES v500
	 * has a 36-bit output address. DMA must never alias a table page. */
	const uint64_t *groups[] = { table_pa, tx_pa, rx_pa };
	_Static_assert(HES_TOUCH_TABLE_PAGES == HES_TOUCH_DMA_PAGES, "three pages per group");
	for (unsigned i = 0; i < HES_TOUCH_TABLE_PAGES; ++i) {
		if (!tables[i])
			return false;
		for (unsigned j = 0; j < i; ++j) {
			if (tables[i] == tables[j])
				return false;
		}
	}
	for (unsigned i = 0; i < 3 * HES_TOUCH_DMA_PAGES; ++i) {
		uint64_t pa = groups[i / HES_TOUCH_DMA_PAGES][i % HES_TOUCH_DMA_PAGES];
		if (!pa || (pa & 0xfffU) || (pa >> 36))
			return false;
		for (unsigned j = 0; j < i; ++j) {
			if (pa == groups[j / HES_TOUCH_DMA_PAGES][j % HES_TOUCH_DMA_PAGES])
				return false;
		}
	}

	for (unsigned i = 0; i < HES_TOUCH_TABLE_PAGES; ++i)
		memset(tables[i], 0, HES_TOUCH_TABLE_ENTRIES * sizeof(uint64_t));
	/* Both buffers share a single 2 MiB region. Leave every other PTE invalid. */
	_Static_assert((HES_TOUCH_IOVA_TX >> 21) == (HES_TOUCH_IOVA_RX >> 21), "one L3 table");
	tables[0][HES_TOUCH_IOVA_TX >> 30] = table_pa[1] | 3U;
	tables[1][(HES_TOUCH_IOVA_TX >> 21) & 511U] = table_pa[2] | 3U;
	const unsigned tx = (HES_TOUCH_IOVA_TX >> 12) & 511U;
	const unsigned rx = (HES_TOUCH_IOVA_RX >> 12) & 511U;
	/* PXN/UXN, nG, AF, inner shareable, AP=RW, MAIR index 1. TX is read-only. */
	const uint64_t leaf = (3ULL << 53) | 0xf47U;
	for (unsigned i = 0; i < HES_TOUCH_DMA_PAGES; ++i) {
		tables[2][tx + i] = tx_pa[i] | leaf | (1U << 7);
		tables[2][rx + i] = rx_pa[i] | leaf;
	}
	return true;
}
