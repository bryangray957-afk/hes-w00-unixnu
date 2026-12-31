/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#include "HesWcd939xProto.h"
#include "HesAudioHapticsHw.h"

/* HES-W00 live FDT: join the codec's rx/tx_swr_ch_map to each master's
 * swr-port-mapping by channel. These are routes, not active stream state. */
static const struct hes_wcd939x_port rx_ports[] = {
	{ 0, 1, 3, 3 }, { 1, 2, 1, 3 }, { 2, 3, 3, 3 },
	{ 3, 4, 1, 1 }, { 4, 5, 3, 3 }, { 5, 9, 3, 3 }
};
static const struct hes_wcd939x_port tx_ports[] = {
	{ 0, 2, 3, 3 }, { 1, 2, 3, 12 }, { 2, 3, 15, 15 }, { 3, 4, 15, 15 }
};
static const struct hes_wcd939x_link rx = {
	.base = HES_WCD_SWR_RX_BASE, .device_id = HES_WCD_SWR_RX_ID,
	.ports = rx_ports, .port_count = sizeof(rx_ports) / sizeof(rx_ports[0])
};
static const struct hes_wcd939x_link tx = {
	.base = HES_WCD_SWR_TX_BASE, .device_id = HES_WCD_SWR_TX_ID,
	.ports = tx_ports, .port_count = sizeof(tx_ports) / sizeof(tx_ports[0])
};

static bool known_master(uint32_t revision)
{
	/* Only use the v1/v2 enumerator layout. */
	return (revision >> 24) == 1U || (revision >> 24) == 2U;
}

bool hes_wcd939x_read_link(uint32_t base, hes_wcd939x_read32 read32, void *ctx,
                          struct hes_wcd939x_link *out)
{
	enum { VERSION = 0, ID_LOW = 0x530, ID_HIGH = 0x534, SLAVE_STATUS = 0x1090 };
	if (!out)
		return false;
	*out = (struct hes_wcd939x_link){0};
	if (!read32 || !ctx || (base != rx.base && base != tx.base))
		return false;
	const struct hes_wcd939x_link *expected = base == rx.base ? &rx : &tx;
	uint32_t revision, status;
	if (!read32(ctx, VERSION, &revision) || !known_master(revision) ||
	    !read32(ctx, SLAVE_STATUS, &status) || status == UINT32_MAX)
		return false;

	/* Dynamic device numbers 1..11. Ignore detached/reserved slots and
	 * recheck status to reject a changing enumeration. No command FIFO. */
	for (unsigned slot = 1; slot <= 11; ++slot) {
		const unsigned state = (status >> (slot * 2U)) & 3U;
		if (state != 1U && state != 2U)
			continue;
		uint32_t lo, hi, after;
		if (!read32(ctx, ID_LOW + slot * 8U, &lo) ||
		    !read32(ctx, ID_HIGH + slot * 8U, &hi))
			return false;
		const uint64_t id = ((uint64_t)hi << 32) | lo;
		if (id != expected->device_id)
			continue;
		if (!read32(ctx, SLAVE_STATUS, &after) || after != status)
			return false;
		*out = *expected;
		out->master_revision = revision;
		return true;
	}
	return false;
}

static bool link_valid(const struct hes_wcd939x_link *link,
                       const struct hes_wcd939x_link *expected)
{
	if (link->base != expected->base || link->device_id != expected->device_id ||
	    !known_master(link->master_revision) || !link->ports ||
	    link->port_count != expected->port_count)
		return false;
	for (size_t i = 0; i < link->port_count; ++i) {
		const struct hes_wcd939x_port *a = &link->ports[i], *b = &expected->ports[i];
		if (a->codec_port != b->codec_port || a->master_port != b->master_port ||
		    a->codec_mask != b->codec_mask || a->master_mask != b->master_mask)
			return false;
	}
	return true;
}

bool hes_wcd939x_snapshot_valid(const struct hes_wcd939x_snapshot *s)
{
	if (!s || s->bus != HES_WCD_BUS || s->addr != HES_WCD_ADDR)
		return false;
	if (s->codec) {
		const uint32_t id = s->codec->device_id, rev = s->codec->revision;
		if ((id != 0x9390U && id != 0x9395U) ||
		    (rev != 0x0100U && rev != 0x0101U && rev != 0x0200U))
			return false;
	}
	return (!s->rx || link_valid(s->rx, &rx)) && (!s->tx || link_valid(s->tx, &tx));
}

struct summary {
	char *dst;
	size_t capacity, length;
};

static void append(struct summary *b, char c)
{
	if (b->length + 1U < b->capacity)
		b->dst[b->length] = c;
	++b->length;
}

static void label(struct summary *b, const char *s)
{
	while (*s)
		append(b, *s++);
}

static void hex(struct summary *b, uint64_t value, unsigned digits)
{
	while (digits)
		append(b, "0123456789abcdef"[(value >> (4U * --digits)) & 15U]);
}

static void describe_link(struct summary *b, const struct hes_wcd939x_link *link)
{
	if (!link) {
		append(b, '?');
		return;
	}
	hex(b, link->device_id, 9);
	append(b, '@');
	hex(b, link->base, 8);
	label(b, " swrm=");
	hex(b, link->master_revision, 8);
	label(b, " ports=");
	hex(b, link->port_count, 1);
}

size_t hes_wcd939x_format(const struct hes_wcd939x_snapshot *s, char *dst, size_t capacity)
{
	if (!dst || !capacity)
		return 0;
	dst[0] = '\0';
	if (!hes_wcd939x_snapshot_valid(s))
		return 0;
	struct summary b = { dst, capacity, 0 };
	label(&b, "WCD939x i2c=");
	hex(&b, s->bus, 1);
	append(&b, '@');
	hex(&b, s->addr, 2);
	label(&b, " id=");
	if (s->codec) {
		hex(&b, s->codec->device_id, 4);
		label(&b, " rev=");
		hex(&b, s->codec->revision, 4);
	} else {
		label(&b, "? rev=?");
	}
	label(&b, " rx=");
	describe_link(&b, s->rx);
	label(&b, " tx=");
	describe_link(&b, s->tx);
	dst[b.length < capacity ? b.length : capacity - 1U] = '\0';
	return b.length;
}
