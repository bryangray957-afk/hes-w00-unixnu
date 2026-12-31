/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#include "HesUsbHostXhci.h"

#define CMD_RUN       (1u << 0)
#define CMD_HCRST     (1u << 1)
#define CMD_INTE      (1u << 2)
#define CMD_HSEE      (1u << 3)
#define CMD_LHCRST    (1u << 7)
#define CMD_CSS       (1u << 8)
#define CMD_CRS       (1u << 9)
#define STS_HALTED    (1u << 0)
#define STS_HSE       (1u << 2)
#define STS_CNR       (1u << 11)
#define STS_HCE       (1u << 12)

#define IR_IMAN       0x00u
#define IR_IMOD       0x04u
#define IR_ERSTSZ     0x08u
#define IR_ERSTBA     0x10u
#define IR_ERDP       0x18u
#define ERDP_EHB      (1u << 3)

bool hes_usb_host_mode_allowed(uint32_t host_mode, uint32_t cdc_mode)
{
	if (host_mode <= 1u)
		return true;
	if (host_mode == 2u)
		return cdc_mode == 0u;
	if (host_mode == 3u)
		return cdc_mode <= 1u; /* cdc=0 off or cdc=1 early handoff; refuse cdc=2 dedicated */
	return false;
}

bool hes_xhci_probe(struct hes_xhci *hc, const struct hes_xhci_io *io)
{
	if (!hc || !io || !io->read32)
		return false;
	*hc = (struct hes_xhci){ .io = *io };
	for (uint32_t i = 0; i < 8; ++i)
		hc->raw[i] = io->read32(io->context, i * 4u);
	return hes_xhci_caps_decode(hc->raw, 8, &hc->caps);
}

static uint32_t rd(const struct hes_xhci *hc, uint32_t offset)
{
	return hc->io.read32(hc->io.context, offset);
}

static void wr(const struct hes_xhci *hc, uint32_t offset, uint32_t value)
{
	hc->io.write32(hc->io.context, offset, value);
}

static void wr64(const struct hes_xhci *hc, uint32_t offset, uint64_t value)
{
	wr(hc, offset, (uint32_t)value);
	wr(hc, offset + 4, (uint32_t)(value >> 32));
}

static void delay(const struct hes_xhci *hc)
{
	if (hc->io.delay)
		hc->io.delay(hc->io.context);
}

bool hes_xhci_status(const struct hes_xhci *hc, uint32_t *cmd, uint32_t *sts)
{
	uint32_t op;
	if (!hc || !hc->io.read32 || !cmd || !sts ||
	    !hes_xhci_op_offset(&hc->caps, HES_XHCI_USBCMD, &op))
		return false;
	*cmd = rd(hc, op);
	*sts = rd(hc, op + HES_XHCI_USBSTS);
	return *cmd != UINT32_MAX && *sts != UINT32_MAX;
}

/* The validated operational block covers all registers used below. */
static bool poll(const struct hes_xhci *hc, uint32_t reg, uint32_t mask,
                 uint32_t want, uint32_t polls)
{
	while (polls--) {
		uint32_t value = rd(hc, hc->caps.op + reg);
		if (value == UINT32_MAX)
			return false;
		if ((value & mask) == want)
			return true;
		delay(hc);
	}
	return false;
}

bool hes_xhci_halt(const struct hes_xhci *hc, uint32_t polls)
{
	uint32_t cmd, op;
	if (!hc || !hc->io.read32 || !hc->io.write32 || !polls ||
	    !hes_xhci_op_offset(&hc->caps, HES_XHCI_USBCMD, &op) ||
	    !poll(hc, HES_XHCI_USBSTS, STS_CNR, 0, polls))
		return false;
	cmd = rd(hc, op);
	if (cmd & (CMD_HCRST | CMD_LHCRST | CMD_CSS | CMD_CRS))
		return false;
	if (cmd & (CMD_RUN | CMD_INTE | CMD_HSEE))
		wr(hc, op, cmd & ~(CMD_RUN | CMD_INTE | CMD_HSEE));
	return poll(hc, HES_XHCI_USBSTS, STS_HALTED | STS_CNR, STS_HALTED, polls);
}

bool hes_xhci_reset(const struct hes_xhci *hc, uint32_t polls)
{
	if (!hes_xhci_halt(hc, polls))
		return false;
	wr(hc, hc->caps.op + HES_XHCI_USBCMD, CMD_HCRST);
	return poll(hc, HES_XHCI_USBCMD, CMD_HCRST, 0, polls) &&
	       poll(hc, HES_XHCI_USBSTS, STS_HALTED | STS_CNR | STS_HCE | STS_HSE,
	            STS_HALTED, polls);
}

bool hes_xhci_read_port(const struct hes_xhci *hc, uint32_t port, uint32_t *raw,
                        struct hes_xhci_port *snapshot)
{
	uint32_t offset;
	if (!hc || !hc->io.read32 || !raw || !snapshot ||
	    !hes_xhci_port_offset(&hc->caps, port, &offset))
		return false;
	*raw = rd(hc, offset);
	return hes_xhci_port_decode(*raw, snapshot);
}

bool hes_xhci_ack_port(const struct hes_xhci *hc, uint32_t port, uint32_t changes)
{
	uint32_t offset, value;
	if (!hc || !hc->io.read32 || !hc->io.write32 ||
	    !hes_xhci_port_offset(&hc->caps, port, &offset) ||
	    !hes_xhci_port_ack_write(rd(hc, offset), changes, &value))
		return false;
	if (value & HES_PORT_CHANGES)
		wr(hc, offset, value);
	return true;
}

/* The control DWORD transfers ownership. Only encode/decode local copies.
 * DMA memory is accessed with individual aligned loads and stores. */
static void publish(void)
{
#if defined(__aarch64__)
	__asm__ volatile("dsb sy" ::: "memory");
#else
	__atomic_thread_fence(__ATOMIC_RELEASE);
#endif
}

static void load_barrier(void)
{
#if defined(__aarch64__)
	__asm__ volatile("dsb ld" ::: "memory");
#else
	__atomic_thread_fence(__ATOMIC_ACQUIRE);
#endif
}

static void post(volatile uint32_t *dst, const uint32_t src[4])
{
	dst[0] = src[0];
	dst[1] = src[1];
	dst[2] = src[2];
	publish();
	dst[3] = src[3];
}

bool hes_xhci_ring_init(struct hes_xhci_ring *r, enum hes_ring_kind kind, uint64_t dma,
                        volatile uint32_t *words, size_t bytes, uint32_t count)
{
	struct hes_ring cursor;
	if (!r || !words || ((uintptr_t)words & 3u) || count > bytes / HES_TRB_BYTES ||
	    !hes_ring_init(&cursor, kind, dma, count))
		return false;
	for (uint32_t i = 0; i < count * 4u; ++i)
		words[i] = 0;
	if (kind == HES_RING_PRODUCER) {
		/* TC set, cycle clear until the first wrap. */
		struct hes_trb link = { .type = HES_TRB_LINK, .parameter = dma, .toggle = true };
		uint32_t wire[4];
		if (!hes_trb_encode(&link, (uint8_t *)wire, sizeof wire))
			return false;
		post(words + (count - 1u) * 4u, wire);
	}
	*r = (struct hes_xhci_ring){ .cursor = cursor, .words = words, .bytes = bytes };
	return true;
}

static bool valid_ring(const struct hes_xhci_ring *r, enum hes_ring_kind kind)
{
	struct hes_ring check;
	return r && r->words && !((uintptr_t)r->words & 3u) && r->cursor.kind == kind &&
	       r->cursor.count <= r->bytes / HES_TRB_BYTES &&
	       hes_ring_init(&check, kind, r->cursor.base, r->cursor.count) &&
	       r->cursor.index < r->cursor.count - (kind == HES_RING_PRODUCER ? 1u : 0u);
}

bool hes_xhci_enqueue(struct hes_xhci_ring *r, const struct hes_trb *command)
{
	/* Reserve the Link and one free slot so the producer cannot lap the HC. */
	if (!command || !valid_ring(r, HES_RING_PRODUCER) ||
	    r->pending >= r->cursor.count - 2u || command->type < HES_TRB_ENABLE_SLOT ||
	    command->type > HES_TRB_NOOP_COMMAND)
		return false;
	struct hes_ring next = r->cursor;
	struct hes_trb trb = *command, link;
	uint32_t wire[4];
	trb.cycle = next.cycle;
	if (!hes_ring_advance(&next, &link) ||
	    !hes_trb_encode(&trb, (uint8_t *)wire, sizeof wire))
		return false;
	if (link.type == HES_TRB_LINK) {
		uint32_t wrap[4];
		if (!hes_trb_encode(&link, (uint8_t *)wrap, sizeof wrap))
			return false;
		/* Make the Link visible before handing over the final command. */
		post(r->words + (next.count - 1u) * 4u, wrap);
	}
	post(r->words + r->cursor.index * 4u, wire);
	r->cursor = next;
	++r->pending;
	return true;
}

bool hes_xhci_complete(struct hes_xhci_ring *r, const struct hes_trb *completion)
{
	if (!completion || completion->type != HES_TRB_COMMAND_COMPLETION ||
	    !completion->completion || completion->completion > 255 ||
	    !valid_ring(r, HES_RING_PRODUCER) || !r->pending || r->pending > r->cursor.count - 2u)
		return false;
	uint32_t slots = r->cursor.count - 1u;
	uint32_t oldest = (r->cursor.index + slots - r->pending) % slots;
	if (completion->parameter != r->cursor.base + oldest * HES_TRB_BYTES)
		return false;
	--r->pending;
	return true;
}

bool hes_xhci_dequeue(struct hes_xhci_ring *r, struct hes_trb *event)
{
	if (!event || !valid_ring(r, HES_RING_EVENT))
		return false;
	const volatile uint32_t *src = r->words + r->cursor.index * 4u;
	uint32_t wire[4];
	wire[3] = src[3];
	if ((wire[3] & 1u) != (uint32_t)r->cursor.cycle)
		return false;
	load_barrier();
	wire[0] = src[0];
	wire[1] = src[1];
	wire[2] = src[2];
	struct hes_trb decoded;
	if (!hes_trb_decode((const uint8_t *)wire, sizeof wire, &decoded) ||
	    decoded.type < HES_TRB_TRANSFER_EVENT || !hes_ring_advance(&r->cursor, NULL))
		return false;
	*event = decoded;
	return true;
}

/* The first 2 KiB hold all 256 DCBAA pointers. Each ring occupies one
 * aligned 4 KiB page, so neither segment can cross a 64 KiB boundary. */
#define ERST_OFFSET      0x0800u
#define SCRATCH_ARRAY    0x0840u
#define COMMAND_OFFSET   0x1000u
#define EVENT_OFFSET     0x2000u
#define SCRATCH_OFFSET   0x3000u
#define HC_PAGE          0x1000u
#define RING_TRBS        (HC_PAGE / HES_TRB_BYTES)
#define VM_MASK          0x3fffu

size_t hes_xhci_dma_bytes(const struct hes_xhci_caps *caps)
{
	uint32_t ir;
	if (!hes_xhci_interrupter_offset(caps, 0, &ir) || caps->scratchpads > 32u)
		return 0;
	return (SCRATCH_OFFSET + caps->scratchpads * HC_PAGE + VM_MASK) & ~VM_MASK;
}

static void store_pointer(volatile uint32_t *words, uint64_t address)
{
	words[0] = (uint32_t)address;
	words[1] = (uint32_t)(address >> 32);
}

static bool stopped(const struct hes_xhci *hc)
{
	uint32_t cmd, sts;
	return hc && hc->io.write32 && hes_xhci_status(hc, &cmd, &sts) &&
	       !(cmd & (CMD_RUN | CMD_HCRST | CMD_LHCRST | CMD_CSS | CMD_CRS | CMD_INTE)) &&
	       (sts & (STS_CNR | STS_HCE | STS_HSE | STS_HALTED)) == STS_HALTED;
}

bool hes_xhci_setup(const struct hes_xhci *hc, struct hes_xhci_rings *rings,
                    uint64_t dma, volatile uint32_t *words, size_t bytes)
{
	uint32_t ir;
	if (!hc || !rings || !words || ((uintptr_t)words & 3u) || !dma || (dma & VM_MASK) ||
	    !hes_xhci_interrupter_offset(&hc->caps, 0, &ir))
		return false;
	size_t need = hes_xhci_dma_bytes(&hc->caps);
	uint64_t limit = hc->caps.ac64 ? UINT64_MAX : UINT32_MAX;
	if (!need || bytes < need || dma > limit || need - 1u > limit - dma || !stopped(hc))
		return false;
	uint32_t op = hc->caps.op;
	uint32_t pages = rd(hc, op + HES_XHCI_PAGESIZE);
	if (pages == UINT32_MAX || !(pages & 1u))
		return false;

	for (uint32_t i = 0; i < COMMAND_OFFSET / 4; ++i)
		words[i] = 0;
	if (!hes_xhci_ring_init(&rings->command, HES_RING_PRODUCER, dma + COMMAND_OFFSET,
	                        words + COMMAND_OFFSET / 4, HC_PAGE, RING_TRBS) ||
	    !hes_xhci_ring_init(&rings->event, HES_RING_EVENT, dma + EVENT_OFFSET,
	                        words + EVENT_OFFSET / 4, HC_PAGE, RING_TRBS))
		return false;
	if (hc->caps.scratchpads) {
		store_pointer(words, dma + SCRATCH_ARRAY);
		for (uint32_t i = 0; i < hc->caps.scratchpads; ++i)
			store_pointer(words + SCRATCH_ARRAY / 4 + 2u * i,
			              dma + SCRATCH_OFFSET + i * HC_PAGE);
		for (size_t i = SCRATCH_OFFSET / 4; i < need / 4; ++i)
			words[i] = 0;
	}
	store_pointer(words + ERST_OFFSET / 4, rings->event.cursor.base);
	words[ERST_OFFSET / 4 + 2] = RING_TRBS;
	publish();

	wr(hc, op + HES_XHCI_CONFIG, hc->caps.slots);
	wr64(hc, op + HES_XHCI_DCBAAP, dma);
	wr64(hc, op + HES_XHCI_CRCR, rings->command.cursor.base | 1u);
	wr(hc, ir + IR_IMAN, 0); /* IE remains masked. No interrupt handler. */
	wr(hc, ir + IR_IMOD, HES_USB_IMOD_NS / 250u);
	wr(hc, ir + IR_ERSTSZ, 1);
	wr64(hc, ir + IR_ERDP, rings->event.cursor.base);
	wr64(hc, ir + IR_ERSTBA, dma + ERST_OFFSET);
	return true;
}

bool hes_xhci_run(const struct hes_xhci *hc, uint32_t polls)
{
	if (!polls || !stopped(hc))
		return false;
	wr(hc, hc->caps.op + HES_XHCI_USBCMD, CMD_RUN);
	return poll(hc, HES_XHCI_USBSTS, STS_CNR | STS_HALTED | STS_HSE | STS_HCE, 0, polls);
}

bool hes_xhci_noop(const struct hes_xhci *hc, struct hes_xhci_rings *rings, uint32_t polls)
{
	uint32_t db, ir, cmd, sts;
	struct hes_trb noop = { .type = HES_TRB_NOOP_COMMAND };
	if (!polls || !hc || !hc->io.write32 || !rings || rings->command.pending ||
	    !valid_ring(&rings->event, HES_RING_EVENT) ||
	    !hes_xhci_doorbell_offset(&hc->caps, 0, &db) ||
	    !hes_xhci_interrupter_offset(&hc->caps, 0, &ir) ||
	    !hes_xhci_status(hc, &cmd, &sts) || !(cmd & CMD_RUN) ||
	    (sts & (STS_HALTED | STS_CNR | STS_HSE | STS_HCE)) ||
	    !hes_xhci_enqueue(&rings->command, &noop))
		return false;
	publish();
	wr(hc, db, 0);
	while (polls--) {
		struct hes_trb event;
		if (!hes_xhci_dequeue(&rings->event, &event)) {
			delay(hc);
			continue;
		}
		const struct hes_ring *cursor = &rings->event.cursor;
		uint64_t next = cursor->base + cursor->index * HES_TRB_BYTES;
		publish();
		wr64(hc, ir + IR_ERDP, next | ERDP_EHB);
		/* Port changes may precede the completion. PORTSC is sampled later. */
		if (event.type != HES_TRB_PORT_CHANGE)
			return hes_xhci_complete(&rings->command, &event) && event.completion == 1;
	}
	return false;
}
