/* SPDX-License-Identifier: BSD-2-Clause-Patent */
/* Single-channel SMEM GLINK v1. Wire layout follows the BSD-2-Clause-Patent
 * BaldurQcomSmem, BaldurQcomGlink and BaldurUsb SOCCP implementations.
 * AP owns TX head and RX tail only. Battery commands are scalar/OEM GET only. */
#include "HesSoccpGlink.h"
#include <string.h>

enum {
	DESC = 478, TX = 479, RX = 480,
	VERSION = 0, VERSION_ACK, OPEN, CLOSE, OPEN_ACK, INTENT, DONE,
	INTENT_REQ, INTENT_ACK, DATA, CLOSE_ACK = 11, CONT, READ_NOTIF,
	DONE_REUSE, SIGNALS,
	LOCAL_COUNT = 4, LOCAL_SIZE = 1024, REMOTE_COUNT = 48
};

struct item {
	volatile uint32_t *words;
	uint32_t bytes;
};

struct channel {
	uint16_t remote;
	bool opened, sent, ack, asked;
	struct { uint32_t id, size; bool valid, busy; } tx[REMOTE_COUNT];
	struct {
		bool offered;
		uint32_t used, left;
		uint8_t packet[HES_SOCCP_MAX_PACKET];
	} rx[LOCAL_COUNT];
};

static struct {
	volatile uint32_t *part, *desc, *ipcc;
	uint32_t size, cacheline;
	struct item tx, rx;
	uint32_t head, tail;
	bool version, agreed, reuse, kick, failed;
	uint64_t retry, due, deadline;
	struct channel ch;
	struct hes_power_poll poll;
	unsigned index;
	bool pending, lost, closing;
	bool battmgr_enabled;
	struct {
		bool enabled, checked, pending, blocked;
		uint64_t deadline;
	} gauge;
	uint32_t client_owner;
	hes_soccp_state_fn client_state;
	hes_soccp_rx_fn client_rx;
	void *client_ctx;
	bool client_up;
	/* One unnumbered request across scalar, gauge and auxiliary clients.
	 * Adapted from Honor 4b012c0 HesSoccpGrant: retire only the request
	 * latch on timeout; a busy buffer and a submitted DATA remain owned. */
	struct {
		uint32_t bytes;
		uint64_t started;
		unsigned backoff;
		bool pending;
	} grant;
	uint64_t now;
	bool clock_seen;
} link;

/* Bracket the nine readings with USB_ONLINE to detect a cable transition. */
static const enum hes_power_field fields[] = {
	HES_USB_ONLINE, HES_BAT_STATUS, HES_BAT_PRESENT, HES_BAT_CAPACITY,
	HES_BAT_VOLTAGE, HES_BAT_CURRENT, HES_BAT_TEMP, HES_USB_VOLTAGE,
	HES_USB_CURRENT, HES_USB_ONLINE
};
#define FIELD_COUNT (sizeof(fields) / sizeof(fields[0]))

static void fence(void)
{
#if defined(__aarch64__) || defined(__arm64__)
	__asm__ volatile("dmb osh" ::: "memory");
#else
	__atomic_thread_fence(__ATOMIC_SEQ_CST);
#endif
}

static bool partition(volatile uint32_t *base, uint32_t bytes)
{
	if (!base || bytes != HES_SMEM_BYTES)
		return false;
	const uint32_t end = bytes - 4096U;
	volatile uint32_t *toc = base + end / 4;
	const uint32_t count = toc[2];
	if (toc[0] != 0x434f5424U || toc[1] != 1 || count > (4096U - 32) / 48)
		return false;
	for (uint32_t i = 0; i < count; ++i) {
		volatile uint32_t *entry = toc + 8 + 12 * i;
		const uint32_t hosts = entry[3], off = entry[0], len = entry[1], line = entry[4];
		if (hosts != HES_SOCCP_REMOTE_PID && hosts != (HES_SOCCP_REMOTE_PID << 16))
			continue;
		if (!off || off > end || len > end - off || len < 64 || ((off | len) & 7) ||
		    line > len || (line & (line - 1)))
			return false;
		volatile uint32_t *p = base + off / 4;
		if (p[0] != 0x54525024U || p[1] != hosts || p[2] != len)
			return false;
		link.part = p;
		link.size = len;
		link.cacheline = line < 16 ? 16 : line;
		return true;
	}
	return false;
}

/* Search both heaps before allocating. Only the mutex owner may supply
 * create, and only for AP items. A missing peer FIFO is normal at boot. */
static bool lookup(unsigned id, uint32_t create, struct item *out)
{
	volatile uint32_t *p = link.part;
	const uint32_t lo = p[3], hi = p[4];
	if (lo < 32 || lo > hi || hi > link.size || ((lo | hi) & 3))
		return false;
	fence();
	for (unsigned cached = 0; cached <= 1; ++cached) {
		const uint32_t header = cached ? link.cacheline : 16;
		uint32_t pos = cached ? link.size : 32;
		while (cached ? pos > hi : pos < lo) {
			const uint32_t room = cached ? pos - hi : lo - pos;
			if (room < header)
				return false;
			volatile uint32_t *e = p + (cached ? pos - header : pos) / 4;
			const uint32_t tag = e[0], size = e[1], pads = e[2];
			const uint32_t skip = cached ? 0 : pads >> 16;
			if ((tag & 0xffff) != 0xa5a5 || (pads & 0xffff) > size ||
			    skip > room - header || size > room - header - skip || ((size | skip) & 3))
				return false;
			if ((tag >> 16) == id) {
				out->words = cached ? e - size / 4 : e + 4 + skip / 4;
				out->bytes = size - (pads & 0xffff);
				return true;
			}
			pos = cached ? pos - header - size : pos + header + skip + size;
		}
	}
	if (!create)
		return true;
	if (create + 16 > hi - lo)
		return false;
	volatile uint32_t *e = p + lo / 4;
	e[0] = (id << 16) | 0xa5a5;
	e[1] = create;
	e[2] = 0;
	e[3] = 0;
	for (uint32_t i = 0; i < create / 4; ++i)
		e[4 + i] = 0;
	fence();
	p[3] = lo + 16 + create;
	*out = (struct item){ e + 4, create };
	return true;
}

static bool fifo_ok(struct item f)
{
	return f.bytes >= 64 && !(f.bytes & 7);
}

static bool cursor(uint32_t pos, struct item f)
{
	return pos < f.bytes && !(pos & 7);
}

bool hes_soccp_init(volatile uint32_t *smem, uint32_t bytes, volatile uint32_t *ipcc,
                    volatile uint32_t *mutex3)
{
	const uint32_t saved_owner = link.client_owner;
	const hes_soccp_state_fn saved_state = link.client_state;
	const hes_soccp_rx_fn saved_rx = link.client_rx;
	void *const saved_ctx = link.client_ctx;
	memset(&link, 0, sizeof(link));
	link.battmgr_enabled = true;
	link.client_owner = saved_owner;
	link.client_state = saved_state;
	link.client_rx = saved_rx;
	link.client_ctx = saved_ctx;
	struct item desc = {0};
	if (!ipcc || !partition(smem, bytes) || !lookup(DESC, 0, &desc) ||
	    !lookup(TX, 0, &link.tx) || !lookup(RX, 0, &link.rx))
		return false;
	if (!desc.words || !link.tx.words) {
		if (!mutex3)
			return false;
		*mutex3 = 1;
		fence();
		if (*mutex3 != 1)
			return false;
		fence();
		const bool ok = lookup(DESC, 32, &desc) && lookup(TX, 0x4000, &link.tx);
		fence();
		*mutex3 = 0;
		fence();
		if (!ok)
			return false;
	}
	if (desc.bytes < 16 || !fifo_ok(link.tx))
		return false;
	const uint32_t peer = desc.words[0], tail = desc.words[2];
	if (!cursor(peer, link.tx) || (link.rx.words &&
	    (!fifo_ok(link.rx) || !cursor(tail, link.rx) || !cursor(desc.words[3], link.rx))))
		return false;
	link.ipcc = ipcc;
	ipcc[2] = ipcc[2] | 1U; /* CLIENT_CONFIG output enable */
	fence();
	link.desc = desc.words;
	link.head = peer; /* Resume at live peer tail, never expose bootloader garbage. */
	link.desc[1] = peer;
	link.tail = tail;
	link.reuse = true;
	fence();
	return true;
}

static bool send_frame(uint32_t cmd, uint32_t cid, uint32_t arg, const void *payload, uint32_t len)
{
	const uint32_t tail = link.desc[0], head = link.head, size = link.tx.bytes;
	const uint32_t bytes = 8 + ((len + 7) & ~7U);
	if (!cursor(tail, link.tx)) {
		link.failed = true;
		return false;
	}
	const uint32_t free_bytes = tail > head ? tail - head : size - head + tail;
	if (free_bytes < bytes + 24)
		return false;
	fence();
	volatile uint32_t *tx = link.tx.words;
	tx[head / 4] = cmd | (cid << 16);
	tx[head / 4 + 1] = arg;
	const uint8_t *src = payload;
	for (uint32_t i = 0; i < bytes - 8; ++i)
		((volatile uint8_t *)tx)[(head + 8 + i) % size] = i < len ? src[i] : 0;
	fence();
	link.head = (head + bytes) % size;
	link.desc[1] = link.head;
	link.kick = true;
	return true;
}

static bool control(uint32_t cmd, uint32_t cid, uint32_t arg)
{
	return send_frame(cmd, cid, arg, NULL, 0);
}

static uint32_t word(uint32_t off)
{
	return link.rx.words[((link.tail + off) % link.rx.bytes) / 4];
}

static void copy_rx(uint8_t *buf, uint32_t off, uint32_t len)
{
	const volatile uint8_t *src = (const volatile uint8_t *)link.rx.words;
	for (uint32_t i = 0; i < len; ++i)
		buf[i] = src[(link.tail + off + i) % link.rx.bytes];
}

static void notify_client_state(bool up)
{
	if (link.client_up == up)
		return;
	link.client_up = up;
	if (link.client_state)
		link.client_state(link.client_ctx, up);
}

static uint32_t get_le32_u(const uint8_t *p)
{
	return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
	       ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static void invalidate(void)
{
	link.poll = (struct hes_power_poll){0};
	link.index = 0;
	link.pending = false;
	link.gauge.pending = false;
	link.gauge.checked = false;
	link.gauge.deadline = 0;
	link.lost = true;
}

static void disconnected(void)
{
	notify_client_state(false);
	invalidate();
	link.ch = (struct channel){0};
	link.closing = false;
	memset(&link.grant, 0, sizeof(link.grant));
	link.gauge.blocked = false; /* a new channel is a new no-transaction-ID epoch */
}

static void reply(const uint8_t *packet)
{
	uint32_t opcode;
	if (!link.battmgr_enabled || !link.pending ||
	    !hes_power_decode_header(packet, HES_BATTMGR_PACKET_BYTES, &opcode))
		return;
	const int32_t online = link.poll.raw[HES_USB_ONLINE];
	if (!hes_power_decode_response(packet, HES_BATTMGR_PACKET_BYTES, fields[link.index], &link.poll))
		return; /* ignore unsolicited traffic, deadline still applies */
	link.pending = false;
	if (++link.index == FIELD_COUNT && online != link.poll.raw[HES_USB_ONLINE])
		invalidate();
}

static void deliver_packet(const uint8_t *packet, uint32_t total)
{
	if (total < 12U)
		return;
	const uint32_t owner = get_le32_u(packet);
	if (owner == HES_HONOR_GAUGE_OWNER) {
		if (link.gauge.pending) {
			struct hes_honor_gauge sample;
			const enum hes_honor_gauge_result rc = hes_power_gauge_response(packet, total, &sample);
			if (rc != HES_HONOR_GAUGE_IGNORE) {
				link.gauge.pending = false;
				link.gauge.checked = true;
				link.poll.gauge_valid = rc == HES_HONOR_GAUGE_VALID;
				if (link.poll.gauge_valid)
					link.poll.gauge = sample;
			}
		}
		return;
	}
	if (owner == HES_BATTMGR_OWNER && total == HES_BATTMGR_PACKET_BYTES) {
		reply(packet);
		return;
	}
	if (link.client_rx && owner == link.client_owner)
		link.client_rx(link.client_ctx, packet, total);
}

static void grant_available(uint32_t size)
{
	if (!link.grant.bytes || size >= link.grant.bytes)
		memset(&link.grant, 0, sizeof(link.grant));
}

static void request_intent(uint32_t bytes)
{
	if (link.grant.pending || !link.clock_seen)
		return;
	if (control(INTENT_REQ, 1, bytes)) {
		link.grant.bytes = bytes;
		link.grant.started = link.now;
		link.grant.pending = true;
	}
}

static void expire_intent(uint64_t now)
{
	static const uint32_t delays[] = { 1000U, 4000U, 15000U, 60000U };
	if (link.grant.pending && now - link.grant.started >= delays[link.grant.backoff]) {
		/* Retain the requested size across expiry: an unrelated small
		 * advertisement cannot erase a larger request's timeout history. */
		link.grant.pending = false;
		if (link.grant.backoff < 3U)
			++link.grant.backoff;
	}
}

static void remember_intent(uint32_t size, uint32_t id)
{
	struct channel *c = &link.ch;
	if (size < HES_BATTMGR_PACKET_BYTES || size > LOCAL_SIZE)
		return;
	unsigned slot = REMOTE_COUNT;
	for (unsigned i = 0; i < REMOTE_COUNT; ++i) {
		if (c->tx[i].valid && c->tx[i].id == id) {
			/* A duplicate advertisement cannot release or resize an in-flight
			 * buffer. Only DONE[_REUSE] retires that DATA ownership. */
			if (c->tx[i].busy)
				return;
			c->tx[i].size = size;
			grant_available(size);
			c->asked = false;
			return;
		}
		if (!c->tx[i].valid)
			slot = i;
	}
	if (slot < REMOTE_COUNT) {
		c->tx[slot].valid = true;
		c->tx[slot].busy = false;
		c->tx[slot].id = id;
		c->tx[slot].size = size;
		grant_available(size);
		c->asked = false;
	}
}

/* One complete frame, or leave the tail in place on backpressure. */
static int receive(void)
{
	struct channel *c = &link.ch;
	const uint32_t head = link.desc[3], size = link.rx.bytes;
	if (!cursor(head, link.rx) || !cursor(link.tail, link.rx))
		return -1;
	const uint32_t avail = (head + size - link.tail) % size;
	if (!avail)
		return 0;
	fence();
	const uint32_t hdr = word(0), cmd = hdr & 0xffff, id = hdr >> 16, arg = word(4);
	const bool ours = c->opened && c->remote == id;
	uint32_t total = 8;
	switch (cmd) {
	case VERSION:
	case VERSION_ACK:
		if (id != 1)
			return -1;
		link.reuse = link.reuse && (arg & 1);
		if (cmd == VERSION && !control(VERSION_ACK, 1, link.reuse))
			return 0;
		if (cmd == VERSION_ACK && arg != (uint32_t)link.reuse &&
		    !control(VERSION, 1, link.reuse))
			return 0;
		if (cmd == VERSION && c->ack)
			disconnected();
		link.agreed = true;
		break;
	case OPEN: {
		const uint32_t len = arg & 0xffff;
		if (!len || len > size - 16)
			return -1;
		total += (len + 7) & ~7U;
		if (total > avail)
			return 0;
		uint8_t name[sizeof(HES_PMIC_GLINK_CHANNEL)];
		if (len != sizeof(name))
			break;
		copy_rx(name, 8, len);
		if (memcmp(name, HES_PMIC_GLINK_CHANNEL, len))
			break;
		if (!control(OPEN_ACK, id, 0))
			return 0;
		if (c->opened)
			disconnected();
		c->remote = (uint16_t)id;
		c->opened = true;
		break;
	}
	case OPEN_ACK:
		if (id == 1 && c->sent)
			c->ack = true;
		break;
	case CLOSE:
		if (!control(CLOSE_ACK, id, 0))
			return 0;
		if (ours) {
			if (!link.closing && c->sent && !control(CLOSE, 1, 0))
				return -1;
			disconnected();
		}
		break;
	case CLOSE_ACK:
		if (id == 1 && link.closing)
			disconnected();
		break;
	case INTENT:
		if (arg > (size - 16) / 8)
			return -1;
		total += arg * 8;
		if (total > avail)
			return 0;
		if (ours)
			for (uint32_t i = 8; i < total; i += 8)
				remember_intent(word(i), word(i + 4));
		break;
	case DONE:
	case DONE_REUSE:
		if (ours) {
			for (unsigned i = 0; i < REMOTE_COUNT; ++i) {
				if (c->tx[i].valid && c->tx[i].id == arg) {
					c->tx[i].busy = false;
					c->tx[i].valid = cmd == DONE_REUSE;
					if (cmd == DONE_REUSE)
						grant_available(c->tx[i].size);
				}
			}
		}
		break;
	case INTENT_REQ:
		/* All four receive buffers are offered proactively. */
		if (ours && !control(INTENT_ACK, 1, 0))
			return 0;
		break;
	case INTENT_ACK:
		/* An ACK carries no request ID and is not an available buffer.
		 * Both acceptance without INTENT and a lost/late denial recover at
		 * the bounded request timeout, without flooding or clearing a newer
		 * request. Only a usable INTENT/DONE_REUSE resets its backoff. */
		break;
	case DATA:
	case CONT: {
		if (avail < 16)
			return 0;
		const uint32_t n = word(8), left = word(12), i = arg - 1;
		if (n > size - 24)
			return -1;
		total = 16 + ((n + 7) & ~7U);
		if (total > avail)
			return 0;
		if (!ours || i >= LOCAL_COUNT || !c->rx[i].offered)
			break;
		const uint32_t used = c->rx[i].used;
		if ((cmd == CONT ? !c->rx[i].left || c->rx[i].left != n + left : used != 0) ||
		    (uint64_t)used + n + left > LOCAL_SIZE)
			return -1;
		const uint32_t total_pkt = used + n + left;
		if (total_pkt <= HES_SOCCP_MAX_PACKET)
			copy_rx(c->rx[i].packet + used, 16, n);
		if (!left) {
			fence();
			if (!control(link.reuse ? DONE_REUSE : DONE, 1, arg))
				return 0;
			if (total_pkt <= HES_SOCCP_MAX_PACKET)
				deliver_packet(c->rx[i].packet, total_pkt);
			c->rx[i].offered = link.reuse;
		}
		c->rx[i].used = left ? used + n : 0;
		c->rx[i].left = left;
		break;
	}
	case READ_NOTIF:
		link.kick = true;
		break;
	case SIGNALS:
		break;
	default:
		return -1;
	}
	link.tail = (link.tail + total) % size;
	fence();
	link.desc[2] = link.tail;
	return 1;
}

/* Ask just before the final USB_ONLINE bracket. OEM has a separate deadline
 * so an unsupported gauge cannot retire the shared USB/UCSI channel. */
static bool gauge_slot(void)
{
	return link.gauge.enabled && !link.gauge.checked && !link.gauge.blocked &&
	       !link.pending && link.index == FIELD_COUNT - 1U;
}

static void progress(uint64_t now)
{
	struct channel *c = &link.ch;
	if (!link.agreed || link.closing)
		return;
	if (!c->sent)
		c->sent = send_frame(OPEN, 1, sizeof(HES_PMIC_GLINK_CHANNEL),
		                     HES_PMIC_GLINK_CHANNEL, sizeof(HES_PMIC_GLINK_CHANNEL));
	if (!c->opened || !c->ack)
		return;
	for (unsigned i = 0; i < LOCAL_COUNT; ++i) {
		const uint32_t pair[] = { LOCAL_SIZE, i + 1 };
		if (!c->rx[i].offered) {
			if (!send_frame(INTENT, 1, 1, pair, sizeof(pair)))
				return;
			c->rx[i].offered = true;
		}
	}
	notify_client_state(true);
	if (!link.battmgr_enabled || link.pending || link.lost || now < link.due ||
	    link.index == FIELD_COUNT)
		return;
	if (gauge_slot()) {
		if (!link.gauge.deadline)
			link.gauge.deadline = now + 1500U;
		if (!link.gauge.pending) {
			uint8_t request[HES_HONOR_GAUGE_REQ_BYTES];
			if (hes_power_gauge_request(request, sizeof(request)) &&
			    hes_soccp_send_raw(request, sizeof(request)) == 0)
				link.gauge.pending = true;
		}
		return;
	}
	for (unsigned i = 0; i < REMOTE_COUNT; ++i) {
		if (!c->tx[i].valid || c->tx[i].busy || c->tx[i].size < HES_BATTMGR_PACKET_BYTES)
			continue;
		uint8_t payload[8 + HES_BATTMGR_PACKET_BYTES] = { HES_BATTMGR_PACKET_BYTES };
		if (hes_power_encode_request(payload + 8, sizeof(payload) - 8, fields[link.index]) &&
		    send_frame(DATA, 1, c->tx[i].id, payload, sizeof(payload))) {
			c->tx[i].busy = true;
			link.pending = true;
			link.deadline = now + 1500;
		}
		return;
	}
	if (!c->asked) {
		c->asked = true;
		link.deadline = now + 1500;
	}
	request_intent(HES_BATTMGR_PACKET_BYTES);
}

bool hes_soccp_set_client(uint32_t owner, hes_soccp_state_fn on_state,
                          hes_soccp_rx_fn on_rx, void *ctx)
{
	if (on_rx && (owner == 0U || owner == HES_BATTMGR_OWNER || owner == HES_HONOR_GAUGE_OWNER))
		return false;
	link.client_owner = owner;
	link.client_state = on_state;
	link.client_rx = on_rx;
	link.client_ctx = ctx;
	link.client_up = false;
	if (hes_soccp_is_up())
		notify_client_state(true);
	return true;
}

void hes_soccp_set_battmgr_enabled(bool enabled)
{
	link.battmgr_enabled = enabled;
}

void hes_soccp_set_gauge_enabled(bool enabled)
{
	link.gauge.enabled = enabled;
}

bool hes_soccp_is_up(void)
{
	return link.desc && !link.failed && !link.closing && link.ch.opened && link.ch.ack;
}

int hes_soccp_send_raw(const void *data, uint32_t len)
{
	if (!data || len < 12U || len > HES_SOCCP_MAX_PACKET || !hes_soccp_is_up())
		return -1;
	struct channel *c = &link.ch;
	unsigned best = REMOTE_COUNT;
	for (unsigned i = 0; i < REMOTE_COUNT; ++i) {
		if (!c->tx[i].valid || c->tx[i].busy || c->tx[i].size < len)
			continue;
		if (best == REMOTE_COUNT || c->tx[i].size < c->tx[best].size)
			best = i;
	}
	if (best == REMOTE_COUNT) {
		request_intent(len);
		return -2;
	}
	uint8_t payload[8 + HES_SOCCP_MAX_PACKET];
	payload[0] = (uint8_t)(len & 0xffU);
	payload[1] = (uint8_t)((len >> 8) & 0xffU);
	payload[2] = (uint8_t)((len >> 16) & 0xffU);
	payload[3] = (uint8_t)((len >> 24) & 0xffU);
	payload[4] = 0;
	payload[5] = 0;
	payload[6] = 0;
	payload[7] = 0;
	memcpy(payload + 8, data, len);
	if (!send_frame(DATA, 1, c->tx[best].id, payload, 8U + len))
		return -2;
	c->tx[best].busy = true;
	return 0;
}

enum hes_soccp_result hes_soccp_poll(uint64_t now, struct hes_power_poll *out)
{
	if (!out)
		return HES_SOCCP_ERROR;
	*out = (struct hes_power_poll){0};
	if (!link.desc || link.failed)
		return HES_SOCCP_ERROR;
	/* All request timestamps come from this single worker clock. Reject a
	 * regression before issuing frames; use subtraction for grant expiry so
	 * its bound does not wrap near UINT64_MAX. */
	if (link.clock_seen && now < link.now) {
		link.failed = true;
		notify_client_state(false);
		invalidate();
		return HES_SOCCP_ERROR;
	}
	link.clock_seen = true;
	link.now = now;
	expire_intent(now);
	if (!link.version)
		link.version = control(VERSION, 1, 1);
	if (!link.rx.words && !lookup(RX, 0, &link.rx))
		link.failed = true;
	/* No transaction ID. Retire the channel before retrying a timed-out GET. */
	if (link.battmgr_enabled && !gauge_slot() && (link.pending || link.index || link.ch.asked) &&
	    now >= link.deadline) {
		invalidate();
		link.closing = control(CLOSE, 1, 0);
		if (!link.closing)
			link.failed = true;
		else
			notify_client_state(false);
	}
	/* Expire before receive: a reply at/after the boundary is not fresh.
	 * Do not reuse this property after timeout until a genuine reconnect. */
	if (gauge_slot() && link.gauge.deadline && now >= link.gauge.deadline) {
		link.gauge.pending = false;
		link.gauge.blocked = true;
		link.poll.gauge_valid = false;
		link.deadline = now + 1500U; /* fresh bound for the final scalar GET */
	}
	if (link.rx.words && !link.failed) {
		if (!fifo_ok(link.rx))
			link.failed = true;
		for (unsigned i = 0; !link.failed && i < 64; ++i) {
			const int rc = receive();
			if (rc < 0)
				link.failed = true;
			if (rc <= 0)
				break;
		}
	}
	if (!link.failed)
		progress(now);
	if (link.failed) {
		notify_client_state(false);
		invalidate();
		return HES_SOCCP_ERROR;
	}
	if (link.kick || (now >= link.retry && link.head != link.desc[0])) {
		fence();
		link.ipcc[3] = (HES_SOCCP_IPCC_CLIENT << 16) | HES_SOCCP_IPCC_SIGNAL;
		fence();
		link.kick = false;
		link.retry = now + 1000;
	}
	if (link.lost) {
		link.lost = false;
		link.due = now + 1000;
		return HES_SOCCP_LOST;
	}
	if (link.battmgr_enabled && link.index == FIELD_COUNT) {
		*out = link.poll;
		link.poll = (struct hes_power_poll){0};
		link.index = 0;
		link.gauge.checked = false;
		link.gauge.deadline = 0;
		link.due = now + 10000;
		return HES_SOCCP_SAMPLE;
	}
	return hes_soccp_is_up() ? HES_SOCCP_READY : HES_SOCCP_WAIT;
}
