/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#include "HesWcn7850BtUart.h"
#include "HesWcn7850Proto.h"

#include <string.h>

enum {
	SE_STATUS = 0x40, M_CLK = 0x48, S_CLK = 0x4c, IF_DISABLE = 0x64, FW_REV = 0x68,
	DMA_MODE = 0x258, TX_CFG = 0x25c, TX_PACK0 = 0x260, TX_PACK1 = 0x264,
	TX_BITS = 0x268, TX_STOP = 0x26c, TX_LEN = 0x270,
	RX_CFG = 0x280, RX_PACK0 = 0x284, RX_PACK1 = 0x288, RX_BITS = 0x28c,
	M_CMD = 0x600, M_IRQ = 0x610, S_CMD = 0x630, S_IRQ = 0x640,
	M_CTRL = 0x604, S_CTRL = 0x634, S_IRQ_CLEAR = 0x648, MANUAL_RFR = 0x2ac,
	TX_DATA = 0x700, RX_DATA = 0x780, TX_STATUS = 0x800, RX_STATUS = 0x804,
	M_ACTIVE = 1U, S_ACTIVE = 1U << 12, UART_START = 1U << 27,
	TX_POLLS = 20, RX_POLLS = 100
};

/* Register facts: Linux v6.12 geni-se.h and qcom_geni_serial.c. This
 * polling lifecycle is independent of Linux's IRQ-driven tty implementation. */
#define RFR_BLOCK (UINT32_C(0x80000000) | 2U)
#define RFR_MASK (UINT32_C(0x80000000) | 3U)
#define CMD_CANCEL 4U
#define CMD_ABORT 2U
#define IRQ_CANCEL (1U << 4)
#define IRQ_ABORT (1U << 5)
#define RX_ERRORS 0x0300000eU
#define RX_ACK (1U | IRQ_CANCEL | IRQ_ABORT)
#define FIFO_WORDS 0x01ffffffU

size_t
hes_wcn_bt_wake(uint8_t *dst, size_t cap)
{
	if (!dst || !cap)
		return 0;
	dst[0] = HES_WCN_BT_WAKE_BYTE;
	return 1;
}

bool
hes_wcn_bt_reset_complete(const uint8_t *src, size_t len, struct hes_wcn_bt_complete *out)
{
	struct hes_wcn_h4 event;
	if (!out || len != HES_WCN_BT_EVENT_BYTES ||
	    hes_wcn_h4_decode(src, len, &event) != len ||
	    event.type != HES_H4_EVT || event.field != 0x0e || event.len != 4 ||
	    event.payload[1] != 3 || event.payload[2] != 0x0c)
		return false;
	*out = (struct hes_wcn_bt_complete){event.payload[0], event.payload[3]};
	return true;
}

bool
hes_wcn_bt_feed(struct hes_wcn_bt_stream *parser, uint8_t byte, struct hes_wcn_bt_complete *out)
{
	if (!parser || !out || parser->used >= sizeof(parser->bytes))
		return false;
	parser->bytes[parser->used++] = byte;
	if (parser->used < sizeof(parser->bytes))
		return false;
	if (hes_wcn_bt_reset_complete(parser->bytes, parser->used, out)) {
		parser->used = 0;
		return true;
	}
	/* Keep overlapping candidates, including an event that began in a
	 * truncated header or immediately after an IBS wake acknowledgement. */
	for (size_t i = 1; i < parser->used; ++i)
		parser->bytes[i - 1] = parser->bytes[i];
	--parser->used;
	return false;
}

static bool
read_reg(const struct hes_wcn_bt_io *io, uint64_t pa, uint32_t *v)
{
	return io->read(io->ctx, pa, v) && *v != UINT32_MAX;
}

static bool
se_read(const struct hes_wcn_bt_io *io, unsigned offset, uint32_t *v)
{
	return read_reg(io, HES_WCN_BT_UART_BASE + offset, v);
}

static bool
clocks(const struct hes_wcn_bt_io *io, struct hes_wcn_bt_census *c)
{
	/* GCC QUP3 master/slave AHB, core, core 2x and SE5 branch status. */
	const uint64_t gcc = HES_WCN_GCC_QUP3;
	uint32_t master, slave, core, twice, se;
	if (!read_reg(io, gcc, &master) || !read_reg(io, gcc + 4, &slave) ||
	    !read_reg(io, gcc + 8, &core) || !read_reg(io, gcc + 0x1c, &twice) ||
	    !read_reg(io, HES_WCN_GCC_SE5, &se))
		return false;
	const uint32_t off = UINT32_C(1) << 31;
	c->wrapper_on = !((master | slave | core | twice) & off) &&
	                (master | slave | core | twice) != 0;
	c->se_on = c->wrapper_on && se && !(se & off);
	return true;
}

static bool
uart_format(const struct hes_wcn_bt_io *io)
{
	/* Only handle the inherited 8N1, four-byte, LSB-first FIFO format.
	 * Each pair of ten-bit packing vectors selects two successive bytes.
	 * Refuse FIFO-disabled hardware, stale errors or an inactive RX command. */
	static const struct { unsigned reg, mask, expected; } checks[] = {
		{IF_DISABLE, 1, 0}, {TX_BITS, 0x3ff, 8}, {RX_BITS, 0x3ff, 8},
		{TX_CFG, 1, 0}, {TX_STOP, 3, 0}, {RX_CFG, 0x10, 0},
		{TX_PACK0, 0xfffff, 0x4380e}, {TX_PACK1, 0xfffff, 0xc3e0e},
		{RX_PACK0, 0xfffff, 0x4380e}, {RX_PACK1, 0xfffff, 0xc3e0e},
		{S_CMD, 0xf8000000U, UART_START},
		{M_IRQ, 0x3300003e, 0}, {S_IRQ, 0x0300003e, 0}
	};
	for (size_t i = 0; i < sizeof(checks) / sizeof(checks[0]); ++i) {
		uint32_t v;
		if (!se_read(io, checks[i].reg, &v) || (v & checks[i].mask) != checks[i].expected)
			return false;
	}
	return true;
}

bool
hes_wcn_bt_census_read(const struct hes_wcn_bt_io *io, struct hes_wcn_bt_census *out)
{
	struct hes_wcn_bt_census c = {0};
	if (!io || !io->read || !out || !clocks(io, &c))
		return false;
	if (c.wrapper_on && !read_reg(io, HES_WCN_QUP3_BASE + 4, &c.version))
		return false;
	if (c.se_on && c.version) {
		if (!se_read(io, FW_REV, &c.firmware) || !se_read(io, SE_STATUS, &c.status) ||
		    !se_read(io, M_CLK, &c.m_clk) || !se_read(io, S_CLK, &c.s_clk) ||
		    !se_read(io, DMA_MODE, &c.dma) || !se_read(io, TX_STATUS, &c.tx_fifo) ||
		    !se_read(io, RX_STATUS, &c.rx_fifo))
			return false;
		c.uart = ((c.firmware >> 8) & 0xffU) == 2;
		c.ready = c.uart && !(c.dma & 1U) && (c.m_clk & 1U) &&
		          (c.m_clk & 0xfff0U) && c.m_clk == c.s_clk &&
		          (c.status & (M_ACTIVE | S_ACTIVE)) == S_ACTIVE &&
		          !c.tx_fifo && !c.rx_fifo && uart_format(io);
	}
	*out = c;
	return true;
}

static bool
se_write(const struct hes_wcn_bt_io *io, unsigned offset, uint32_t v)
{
	return io->write(io->ctx, HES_WCN_BT_UART_BASE + offset, v);
}

static bool
rfr_block(const struct hes_wcn_bt_io *io)
{
	uint32_t v;
	return se_write(io, MANUAL_RFR, RFR_BLOCK) &&
	       se_read(io, MANUAL_RFR, &v) && v == RFR_BLOCK;
}

static bool
uart_quiet(const struct hes_wcn_bt_io *io)
{
	struct hes_wcn_bt_census c = {0};
	uint32_t status, mctrl, sctrl, tx, rx;
	return clocks(io, &c) && c.se_on &&
	       se_read(io, SE_STATUS, &status) && !(status & (M_ACTIVE | S_ACTIVE)) &&
	       se_read(io, M_CTRL, &mctrl) && !mctrl &&
	       se_read(io, S_CTRL, &sctrl) && !sctrl &&
	       se_read(io, TX_STATUS, &tx) && !(tx & FIFO_WORDS) &&
	       se_read(io, RX_STATUS, &rx) && !(rx & FIFO_WORDS);
}

/* Require the requested completion, inactive RX and a retired command, all
 * observed in the same bounded poll. A late cancel cannot complete an abort.
 * Do not read RX_DATA: unexpected bytes remain for owner recovery. */
static bool
rx_complete(const struct hes_wcn_bt_io *io, uint32_t completion)
{
	for (unsigned i = 0; i < TX_POLLS; ++i) {
		struct hes_wcn_bt_census c = {0};
		uint32_t irq, ctrl, status;
		if (!clocks(io, &c) || !c.se_on ||
		    !se_read(io, S_IRQ, &irq) || (irq & RX_ERRORS) ||
		    !se_read(io, S_CTRL, &ctrl) || !se_read(io, SE_STATUS, &status))
			return false;
		if ((irq & completion) && !ctrl &&
		    !(status & S_ACTIVE))
			return true;
		io->sleep_ms(io->ctx, 1);
	}
	return false;
}

static bool
rx_ack(const struct hes_wcn_bt_io *io)
{
	uint32_t irq;
	if (!se_read(io, S_IRQ, &irq) || (irq & RX_ERRORS))
		return false;
	/* Acknowledge only lifecycle status that was actually observed. FIFO
	 * and error status belong to their consumer and are never cleared here. */
	if ((irq & RX_ACK) && !se_write(io, S_IRQ_CLEAR, irq & RX_ACK))
		return false;
	return se_read(io, S_IRQ, &irq) && !(irq & (RX_ACK | RX_ERRORS));
}

static void
rx_contain(struct hes_wcn_bt_uart_session *uart)
{
	uart->quiesced = false;
	struct hes_wcn_bt_census c = {0};
	/* Never touch an inaccessible/clock-gated engine. Keep the failed
	 * session poisoned even if containment later confirms an idle UART. */
	if (!clocks(&uart->io, &c) || !c.se_on || !rfr_block(&uart->io))
		return;
	if (se_write(&uart->io, S_CTRL, CMD_ABORT) &&
	    rx_complete(&uart->io, IRQ_ABORT)) {
		(void)rx_ack(&uart->io);
		uart->quiesced = uart_quiet(&uart->io);
	}
}

bool
hes_wcn_bt_uart_init(struct hes_wcn_bt_uart_session *uart, const struct hes_wcn_bt_io *io)
{
	struct hes_wcn_bt_census c;
	uint32_t rfr, cmd, mctrl, sctrl;
	if (!uart || uart->phase != HES_BT_UART_UNINIT || !io || !io->read ||
	    !io->write || !io->sleep_ms || !hes_wcn_bt_census_read(io, &c) || !c.ready ||
	    !se_read(io, M_CTRL, &mctrl) || mctrl ||
	    !se_read(io, S_CTRL, &sctrl) || sctrl ||
	    !se_read(io, MANUAL_RFR, &rfr) || (rfr & ~RFR_MASK) ||
	    ((rfr & (1U << 31)) && (rfr & 3U) != 1U) ||
	    !se_read(io, S_CMD, &cmd))
		return false;
	uart->io = *io;
	uart->rx_command = cmd;
	uart->rfr = rfr;
	uart->quiesced = false;
	uart->phase = HES_BT_UART_RUNNING;
	return true;
}

bool
hes_wcn_bt_uart_stop(void *ctx)
{
	struct hes_wcn_bt_uart_session *uart = ctx;
	struct hes_wcn_bt_census c;
	uint32_t mctrl, sctrl, rfr, command;
	if (!uart || uart->phase != HES_BT_UART_RUNNING)
		return false;
	uart->phase = HES_BT_UART_FAILED;
	uart->quiesced = false;
	const struct hes_wcn_bt_io *io = &uart->io;
	/* setup's send already waited for TX drain. Refuse concurrent issue,
	 * pending data and stale cancel/abort state before making any writes. */
	if (!hes_wcn_bt_census_read(io, &c) || !c.ready ||
	    !se_read(io, M_CTRL, &mctrl) || mctrl ||
	    !se_read(io, S_CTRL, &sctrl) || sctrl ||
	    !se_read(io, MANUAL_RFR, &rfr) || rfr != uart->rfr ||
	    !se_read(io, S_CMD, &command) || command != uart->rx_command)
		return false;
	if (!rfr_block(io) || !se_write(io, S_CTRL, CMD_CANCEL) ||
	    !rx_complete(io, IRQ_CANCEL)) {
		rx_contain(uart);
		return false;
	}
	/* Cancellation may expose a final partial FIFO word. Preserve it and
	 * refuse the clock change instead of flushing an unknown H4 prefix. */
	if (!uart_quiet(io) || !rx_ack(io) || !uart_quiet(io))
		return false;
	uart->quiesced = true;
	uart->phase = HES_BT_UART_STOPPED;
	return true;
}

bool
hes_wcn_bt_uart_restart(void *ctx)
{
	struct hes_wcn_bt_uart_session *uart = ctx;
	if (!uart || uart->phase != HES_BT_UART_STOPPED || !uart->quiesced)
		return false;
	uart->phase = HES_BT_UART_FAILED;
	uart->quiesced = false;
	const struct hes_wcn_bt_io *io = &uart->io;
	struct hes_wcn_bt_census initial;
	uint32_t rfr;
	if (!uart_quiet(io) || !hes_wcn_bt_census_read(io, &initial) || !initial.uart ||
	    (initial.dma & 1U) || !(initial.m_clk & 1U) ||
	    !(initial.m_clk & 0xfff0U) || initial.m_clk != initial.s_clk || !uart_format(io) ||
	    !se_read(io, MANUAL_RFR, &rfr) || rfr != RFR_BLOCK)
		return false;
	uart->quiesced = false;
	if (se_write(io, S_CMD, uart->rx_command)) {
		for (unsigned i = 0; i < TX_POLLS; ++i) {
			struct hes_wcn_bt_census c;
			if (!hes_wcn_bt_census_read(io, &c) || !c.se_on)
				break;
			if ((c.status & (M_ACTIVE | S_ACTIVE)) == S_ACTIVE) {
				/* Once RX is active, a bad format/FIFO/IRQ observation is a
				 * failure, not a startup delay that can be polled away. */
				if (!c.ready)
					break;
				/* RX must be ready at the new divider before RFR is released. */
				if (!se_write(io, MANUAL_RFR, uart->rfr) ||
				    !se_read(io, MANUAL_RFR, &rfr) || rfr != uart->rfr)
					break;
				uart->phase = HES_BT_UART_RUNNING;
				return true;
			}
			io->sleep_ms(io->ctx, 1);
		}
	}
	rx_contain(uart);
	return false;
}

static enum hes_wcn_bt_result
transmit(const struct hes_wcn_bt_io *io, const uint8_t *bytes, unsigned count)
{
	uint32_t word = 0;
	for (unsigned i = 0; i < count; ++i)
		word |= (uint32_t)bytes[i] << (8 * i);

	const uint64_t se = HES_WCN_BT_UART_BASE;
	if (!io->write(io->ctx, se + TX_LEN, count) ||
	    !io->write(io->ctx, se + M_CMD, UART_START) ||
	    !io->write(io->ctx, se + TX_DATA, word))
		return HES_BT_IO_ERROR;
	for (unsigned i = 0; i < TX_POLLS; ++i) {
		uint32_t status, irq, fifo;
		if (!se_read(io, SE_STATUS, &status) || !(status & S_ACTIVE) ||
		    !se_read(io, M_IRQ, &irq) || (irq & 0x3300003eU) ||
		    !se_read(io, TX_STATUS, &fifo))
			return HES_BT_IO_ERROR;
		if (!(status & M_ACTIVE) && !fifo)
			return HES_BT_COMPLETE;
		io->sleep_ms(io->ctx, 1);
	}
	return HES_BT_TIMEOUT;
}

enum hes_wcn_bt_result
hes_wcn_bt_reset_probe(const struct hes_wcn_bt_io *io, struct hes_wcn_bt_complete *out)
{
	struct hes_wcn_bt_census c;
	uint8_t wake, cmd[4];
	if (!io || !io->write || !io->sleep_ms || !out ||
	    !hes_wcn_bt_census_read(io, &c) || !c.ready ||
	    hes_wcn_bt_wake(&wake, 1) != 1 || hes_wcn_h4_reset(cmd, sizeof(cmd)) != sizeof(cmd))
		return HES_BT_SKIPPED;

	enum hes_wcn_bt_result result = transmit(io, &wake, 1);
	if (result != HES_BT_COMPLETE)
		return result;
	io->sleep_ms(io->ctx, 5);
	/* A wake acknowledgement may already be waiting in RX. */
	uint32_t status, tx;
	if (!clocks(io, &c) || !c.se_on || !se_read(io, SE_STATUS, &status) ||
	    (status & (M_ACTIVE | S_ACTIVE)) != S_ACTIVE || !se_read(io, TX_STATUS, &tx) || tx)
		return HES_BT_IO_ERROR;
	result = transmit(io, cmd, sizeof(cmd));
	if (result != HES_BT_COMPLETE)
		return result;

	struct hes_wcn_bt_stream parser = {0};
	for (unsigned i = 0; i < RX_POLLS; ++i) {
		uint32_t fifo, word, irq;
		if (!se_read(io, S_IRQ, &irq) || (irq & 0x0300003eU) ||
		    !se_read(io, RX_STATUS, &fifo))
			return HES_BT_IO_ERROR;
		uint32_t words = fifo & 0x1ffffffU;
		if (!words) {
			io->sleep_ms(io->ctx, 1);
			continue;
		}
		unsigned n = 4;
		if (words == 1 && (fifo >> 31)) {
			unsigned valid = (fifo >> 28) & 7U;
			if (valid > 4)
				return HES_BT_IO_ERROR;
			if (valid)
				n = valid;
		}
		if (!io->read(io->ctx, HES_WCN_BT_UART_BASE + RX_DATA, &word))
			return HES_BT_IO_ERROR;
		for (unsigned j = 0; j < n; ++j)
			if (hes_wcn_bt_feed(&parser, (uint8_t)(word >> (8 * j)), out))
				return HES_BT_COMPLETE;
	}
	return HES_BT_TIMEOUT;
}

bool
hes_wcn_bt_uart_send(const struct hes_wcn_bt_io *io, const uint8_t *cmd, size_t len)
{
	struct hes_wcn_bt_census c;
	struct hes_wcn_h4 frame;
	const uint64_t se = HES_WCN_BT_UART_BASE;
	if (!io || !io->write || !io->sleep_ms || !len ||
	    hes_wcn_h4_decode(cmd, len, &frame) != len || frame.type != HES_H4_CMD ||
	    !hes_wcn_bt_census_read(io, &c) || !c.ready ||
	    !io->write(io->ctx, se + TX_LEN, (uint32_t)len) ||
	    !io->write(io->ctx, se + M_CMD, UART_START))
		return false;

	/* Feed only an empty FIFO. No assumption about the inherited FIFO depth. */
	size_t at = 0;
	unsigned waits = 0;
	while (waits < TX_POLLS) {
		uint32_t irq, status, fifo;
		if (!clocks(io, &c) || !c.se_on || !se_read(io, M_IRQ, &irq) ||
		    (irq & 0x3300003eU) || !se_read(io, SE_STATUS, &status) ||
		    !(status & S_ACTIVE) || !se_read(io, TX_STATUS, &fifo))
			return false;
		if (!fifo && at < len) {
			uint32_t word = 0;
			for (unsigned j = 0; j < 4 && at < len; ++j)
				word |= (uint32_t)cmd[at++] << (8 * j);
			if (!io->write(io->ctx, se + TX_DATA, word))
				return false;
			waits = 0;
		} else if (!fifo && !(status & M_ACTIVE)) {
			return true;
		} else {
			io->sleep_ms(io->ctx, 1);
			++waits;
		}
	}
	return false;
}

size_t
hes_wcn_bt_uart_event(const struct hes_wcn_bt_io *io, uint8_t *dst, size_t cap)
{
	if (!io || !io->read || !io->sleep_ms || !dst || cap < 3)
		return 0;
	uint8_t bytes[3 + UINT8_MAX];
	size_t used = 0;
	for (unsigned i = 0; i < RX_POLLS; ++i) {
		struct hes_wcn_bt_census c;
		uint32_t irq, fifo, word;
		if (!clocks(io, &c) || !c.se_on || !se_read(io, S_IRQ, &irq) ||
		    (irq & 0x0300003eU) || !se_read(io, RX_STATUS, &fifo))
			return 0;
		uint32_t words = fifo & 0x1ffffffU;
		if (!words) {
			io->sleep_ms(io->ctx, 1);
			continue;
		}
		unsigned n = words == 1 && (fifo >> 31) ? (fifo >> 28) & 7U : 4;
		if (!n)
			n = 4;
		if (n > 4 || n > sizeof(bytes) - used ||
		    !io->read(io->ctx, HES_WCN_BT_UART_BASE + RX_DATA, &word))
			return 0;
		for (unsigned j = 0; j < n; ++j)
			bytes[used++] = (uint8_t)(word >> (8 * j));
		if (used < 3)
			continue;
		size_t total = hes_wcn_h4_size(bytes, used);
		if (bytes[0] != HES_H4_EVT || total < used || total > cap)
			return 0;
		if (used == total) {
			for (size_t j = 0; j < total; ++j)
				dst[j] = bytes[j];
			return total;
		}
	}
	return 0;
}

void
hes_wcn_bt_rx_init(struct hes_wcn_bt_rx *rx)
{
	if (rx)
		memset(rx, 0, sizeof(*rx));
}

static size_t
rx_extract(struct hes_wcn_bt_rx *rx, uint8_t *dst, size_t cap)
{
	if (!rx || rx->poisoned)
		return 0;
	if (rx->used > sizeof(rx->carry)) {
		rx->poisoned = true;
		return 0;
	}
	if (!rx->used)
		return 0;
	if (rx->carry[0] != HES_H4_EVT || cap < 3) {
		rx->poisoned = true;
		return 0;
	}
	if (rx->used < 3)
		return 0;
	size_t total = hes_wcn_h4_size(rx->carry, rx->used);
	if (!total || total > HES_WCN_BT_STREAM_BYTES || total > cap) {
		rx->poisoned = true;
		return 0;
	}
	if (rx->used < total)
		return 0;
	for (size_t i = 0; i < total; ++i)
		dst[i] = rx->carry[i];
	size_t remain = rx->used - total;
	if (remain)
		memmove(rx->carry, rx->carry + total, remain);
	rx->used = remain;
	return total;
}

size_t
hes_wcn_bt_uart_event_stream(const struct hes_wcn_bt_io *io,
                             struct hes_wcn_bt_rx *rx,
                             uint8_t *dst, size_t cap)
{
	if (!rx)
		return 0;
	if (rx->poisoned)
		return 0;
	if (!io || !io->read || !io->sleep_ms || !dst || cap < 3) {
		rx->poisoned = true;
		return 0;
	}
	/* Complete events already carried from an earlier FIFO word need no
	 * new MMIO access, even if the FIFO is now empty. */
	size_t n = rx_extract(rx, dst, cap);
	if (n || rx->poisoned)
		return n;
	/* Idle polls and successful FIFO reads are bounded separately. Every
	 * productive read adds at least one byte toward the current event, so
	 * a valid maximum event needs at most HES_WCN_BT_STREAM_BYTES reads even
	 * with one-byte FIFO chunks. Never reset either counter on progress. */
	unsigned idle = 0, reads = 0;
	while (idle < RX_POLLS && reads < HES_WCN_BT_STREAM_BYTES) {
		struct hes_wcn_bt_census c;
		uint32_t irq, fifo, word;
		if (!clocks(io, &c) || !c.se_on || !se_read(io, S_IRQ, &irq) ||
		    (irq & 0x0300003eU) || !se_read(io, RX_STATUS, &fifo)) {
			rx->poisoned = true;
			return 0;
		}
		uint32_t words = fifo & 0x1ffffffU;
		if (!words) {
			io->sleep_ms(io->ctx, 1);
			++idle;
			continue;
		}
		unsigned count = words == 1 && (fifo >> 31) ? (fifo >> 28) & 7U : 4;
		if (!count)
			count = 4;
		if (count > 4 || count > sizeof(rx->carry) - rx->used ||
		    !io->read(io->ctx, HES_WCN_BT_UART_BASE + RX_DATA, &word)) {
			rx->poisoned = true;
			return 0;
		}
		++reads;
		for (unsigned j = 0; j < count; ++j)
			rx->carry[rx->used++] = (uint8_t)(word >> (8 * j));
		n = rx_extract(rx, dst, cap);
		if (n)
			return n;
		if (rx->poisoned)
			return 0;
	}
	rx->poisoned = true;
	return 0;
}
