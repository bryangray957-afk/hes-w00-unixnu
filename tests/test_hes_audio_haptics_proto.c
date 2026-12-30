/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#include <assert.h>
#include <stdio.h>

#include "HesAudioHapticsHw.h"
#include "HesAw8693xProto.h"
#include "HesFs192xProbe.h"

static void test_wiring(void)
{
	assert(HES_AUDIO_TLMM_BASE == 0x0F100000U);
	assert(HES_AW_BUS == 22 && HES_AW_SE_BASE == 0x1A8C000);
	assert(HES_AW_RIGHT_ADDR == 0x5A && HES_AW_LEFT_ADDR == 0x5B);
	assert(HES_AW_RIGHT_RESET_GPIO == 216 && HES_AW_RIGHT_IRQ_GPIO == 99);
	assert(HES_AW_LEFT_RESET_GPIO == 215 && HES_AW_LEFT_IRQ_GPIO == 95);
	assert(HES_FS_BUS == 24 && HES_FS_SE_BASE == 0x990000);
	assert(HES_FS_CH2_ADDR == 0x50 && HES_FS_CH1_ADDR == 0x51);
	assert(HES_FS_SDZ_GPIO == 173 && HES_FS_INTZ_GPIO == 175);
	assert(HES_WCD_BUS == 3 && HES_WCD_ADDR == 14 && HES_WCD_SE_BASE == 0xA8C000);
	assert(HES_WCD_SWR_RX_ID == UINT64_C(0xE01170224));
	assert(HES_WCD_SWR_TX_ID == UINT64_C(0xE01170223));
}

static void test_fs_reads(void)
{
	struct hes_fs192x_reading result;
	const uint8_t sample[] = { 0x12, 0xAB };
	for (uint32_t reg = 0; reg <= UINT16_MAX; ++reg) {
		bool allowed = reg == 0 || reg == 3 || reg == 4;
		assert(hes_fs192x_is_safe_readonly_reg(reg) == allowed);
		for (uint32_t addr = 0x50; addr <= 0x51; ++addr) {
			assert(hes_fs192x_allow_read(24, addr, reg, 2) == allowed);
			assert(hes_fs192x_decode_read(24, addr, reg, sample, 2, &result) == allowed);
			if (allowed)
				assert(result.reg == reg && result.value == 0x12AB);
		}
	}
	for (uint32_t addr = 0; addr < 256; ++addr)
		assert(hes_fs192x_allow_read(24, addr, 3, 2) == (addr == 0x50 || addr == 0x51));

	assert(!hes_fs192x_allow_read(8, 0x50, 3, 2)); /* camera EEPROM */
	assert(!hes_fs192x_allow_read(24, 0x150, 3, 2));
	assert(!hes_fs192x_allow_read(24, 0x50, 0x10003, 2));
	assert(!hes_fs192x_allow_read(24, 0x50, UINT32_MAX, 2));
	assert(!hes_fs192x_allow_read(24, 0x50, 3, SIZE_MAX));
	assert(!hes_fs192x_decode_read(24, 0x50, 3, sample, 0, &result));
	assert(!hes_fs192x_decode_read(24, 0x50, 3, sample, 1, &result));
	assert(!hes_fs192x_decode_read(24, 0x50, 3, sample, 3, &result));
	assert(!hes_fs192x_decode_read(24, 0x50, 3, NULL, 2, &result));
	assert(!hes_fs192x_decode_read(24, 0x50, 3, sample, 2, NULL));
	const uint8_t low[] = { 0, 0 }, high[] = { 0xFF, 0xFF };
	assert(!hes_fs192x_decode_read(24, 0x50, 3, low, 2, &result));
	assert(!hes_fs192x_decode_read(24, 0x50, 3, high, 2, &result));
	assert(hes_fs192x_decode_read(24, 0x51, 4, low, 2, &result));
	assert(result.reg == HES_FS192X_REVID && result.value == 0);
	assert(hes_fs192x_decode_read(24, 0x51, 0, high, 2, &result));
	assert(result.reg == HES_FS192X_STATUS && result.value == UINT16_MAX);
}

static void test_status(void)
{
	for (uint32_t raw = 0; raw <= UINT16_MAX; ++raw) {
		struct hes_fs192x_status s = hes_fs192x_decode_status((uint16_t)raw);
		assert(s.raw == raw && s.unclassified == (raw & 0xB080U));
		unsigned levels = s.boost_ov | (s.pll << 1) | (s.over_temp << 2) |
		                  (s.over_voltage << 3) | (s.uvlo << 4) | (s.over_current << 5) |
		                  (s.clock << 6) | (s.temp_warning << 8) | (s.bops << 9) |
		                  (s.bolds << 10) | (s.inds << 11) | (s.vddps << 14);
		assert((levels | s.unclassified) == raw);
	}
	for (unsigned raw = 0; raw < 256; ++raw) {
		struct hes_aw_status s = hes_aw8693x_decode_status((uint8_t)raw);
		unsigned levels = s.done | (s.over_temp << 1) | (s.over_current << 2) |
		                  (s.fifo_almost_full << 3) | (s.fifo_almost_empty << 4) |
		                  (s.under_voltage << 5) | (s.possible_boost_ov << 6) |
		                  (s.possible_boost_short << 7);
		assert(levels == raw && s.faults == (raw & 0xE6));
	}
}

static void test_aw_math(void)
{
	assert(hes_aw8693x_chip_id_valid(0x9370));
	assert(hes_aw8693x_chip_id_valid(0x9380));
	assert(!hes_aw8693x_chip_id_valid(0x9360));
	assert(!hes_aw8693x_chip_id_valid(0x19370));
	assert(!hes_aw8693x_chip_id_valid(0x7093));
	assert(hes_aw8693x_clamp_gain(0) == 0);
	assert(hes_aw8693x_clamp_gain(31) == 31);
	assert(hes_aw8693x_clamp_gain(32) == 32);
	assert(hes_aw8693x_clamp_gain(33) == 32);
	assert(hes_aw8693x_clamp_gain(UINT32_MAX) == 32);
	assert(hes_aw8693x_f0_decihz(0) == 0);
	assert(hes_aw8693x_f0_decihz(1) == 3840000);
	assert(hes_aw8693x_f0_decihz(2259) == 1700);
	assert(hes_aw8693x_f0_decihz(UINT16_MAX) == 59);
	struct hes_aw_calibration c;
	assert(!hes_aw8693x_calibrate(1700, NULL));
	assert(!hes_aw8693x_calibrate(0, &c));
	assert(!hes_aw8693x_calibrate(UINT32_MAX, &c));
	assert(!hes_aw8693x_calibrate(1444, &c));
	assert(!hes_aw8693x_calibrate(1956, &c));
	assert(hes_aw8693x_calibrate(1445, &c) && c.steps == -63 && c.trim_code == 65);
	assert(hes_aw8693x_calibrate(1955, &c) && c.steps == 63 && c.trim_code == 63);
	assert(hes_aw8693x_calibrate(1700, &c) && c.steps == 0 && c.trim_code == 0);
	assert(hes_aw8693x_calibrate(1696, &c) && c.steps == -1 && c.trim_code == 127);
	assert(hes_aw8693x_calibrate(1704, &c) && c.steps == 1 && c.error_decihz == 4);
}

static const struct hes_aw_wave ram = {
	.mode = HES_AW_RAM, .gain = 200, .duration_ms = 60, .samples = 360,
	.plays = 4, .wave_id = 127, .content_verified = true
};

static const struct hes_aw_wave rtp = {
	.mode = HES_AW_RTP, .gain = 8, .duration_ms = 2, .samples = 25,
	.plays = 1, .wave_id = 0, .content_verified = true
};

static const struct hes_aw_snapshot idle = {
	.bus = 22, .addr = 0x5A, .chip_id = 0x9370, .playcfg1 = 0x0F,
	.stop_verified = true, .drive_verified = true
};

static void test_descriptors(void)
{
	assert(!hes_aw8693x_duration_valid(0));
	assert(hes_aw8693x_duration_valid(1));
	assert(hes_aw8693x_duration_valid(60));
	assert(!hes_aw8693x_duration_valid(61));
	assert(!hes_aw8693x_duration_valid(UINT32_MAX));
	assert(!hes_aw8693x_wave_valid(NULL));
	assert(hes_aw8693x_wave_valid(&ram) && hes_aw8693x_wave_valid(&rtp));
	struct hes_aw_wave w = ram;
	w.wave_id = 0;
	assert(!hes_aw8693x_wave_valid(&w));
	w.wave_id = 128;
	assert(!hes_aw8693x_wave_valid(&w));
	w.wave_id = 1;
	w.plays = 0;
	assert(!hes_aw8693x_wave_valid(&w));
	w.plays = 5;
	w.samples = 288;
	assert(!hes_aw8693x_wave_valid(&w));
	w = ram;
	w.samples = UINT32_MAX;
	assert(!hes_aw8693x_wave_valid(&w));
	w.samples = 361;
	assert(!hes_aw8693x_wave_valid(&w));
	w = rtp;
	w.wave_id = 1;
	assert(!hes_aw8693x_wave_valid(&w));
	w.wave_id = 0;
	w.plays = 2;
	w.samples = 13;
	assert(!hes_aw8693x_wave_valid(&w));
	w = rtp;
	w.samples = 24;
	assert(!hes_aw8693x_wave_valid(&w));
	w.duration_ms = 1;
	assert(hes_aw8693x_wave_valid(&w));
	w.samples = 0;
	assert(!hes_aw8693x_wave_valid(&w));
	w = rtp;
	w.gain = 0;
	assert(!hes_aw8693x_wave_valid(&w));
	w = ram;
	w.mode = HES_AW_ACTIVE;
	assert(!hes_aw8693x_wave_valid(&w));
	w = ram;
	w.content_verified = false;
	assert(!hes_aw8693x_wave_valid(&w));
	struct hes_aw_plan p;
	assert(!hes_aw8693x_plan(HES_AW_ACTIVE, HES_AW_PLAY, &idle, &w, &p));
	assert(!p.count);
}

static void check_write(struct hes_aw_write w, unsigned reg, unsigned mask, unsigned bits)
{
	assert(w.reg == reg && w.mask == mask && w.bits == bits);
	assert((bits & ~mask) == 0);
}

static void check_stop(const struct hes_aw_plan *p, enum hes_aw_state next)
{
	assert(p->next == next && p->count == 2);
	check_write(p->writes[0], 0x08, 0x03, 3);
	check_write(p->writes[1], 0x09, 0xFF, 1);
}

static void test_playback(void)
{
	struct hes_aw_plan p;
	struct hes_aw_snapshot s = idle;
	assert(hes_aw8693x_plan(HES_AW_STANDBY, HES_AW_ARM, &s, NULL, &p));
	assert(p.next == HES_AW_ACTIVE && !p.count);
	assert(hes_aw8693x_plan(p.next, HES_AW_PLAY, &s, &ram, &p));
	assert(p.bus == 22 && p.addr == 0x5A && p.next == HES_AW_RAM && p.count == 7);
	check_write(p.writes[0], 0x07, 0xFF, 32);
	check_write(p.writes[1], 0x0A, 0xFF, 127);
	check_write(p.writes[2], 0x0B, 0xFF, 0);
	check_write(p.writes[3], 0x12, 0xFF, 0x30);
	check_write(p.writes[4], 0x16, 0x0F, 0);
	check_write(p.writes[5], 0x08, 0x03, 0);
	check_write(p.writes[6], 0x09, 0xFF, 1);
	s.glbrd5 = 0xA7;
	assert(hes_aw8693x_plan(p.next, HES_AW_OBSERVE, &s, NULL, &p));
	assert(p.next == HES_AW_RAM && !p.count);
	assert(hes_aw8693x_plan(p.next, HES_AW_STOP, &s, NULL, &p));
	check_stop(&p, HES_AW_STOPPING);
	assert(hes_aw8693x_plan(p.next, HES_AW_OBSERVE, &s, NULL, &p));
	assert(p.next == HES_AW_STOPPING && !p.count);
	s.glbrd5 = 0xF0;
	assert(hes_aw8693x_plan(p.next, HES_AW_OBSERVE, &s, NULL, &p));
	assert(p.next == HES_AW_STANDBY && !p.count);

	s.addr = 0x5B;
	s.chip_id = 0x9380;
	assert(hes_aw8693x_plan(p.next, HES_AW_ARM, &s, NULL, &p));
	assert(hes_aw8693x_plan(p.next, HES_AW_PLAY, &s, &rtp, &p));
	assert(p.addr == 0x5B && p.next == HES_AW_RTP && p.count == 3);
	check_write(p.writes[0], 0x07, 0xFF, 8);
	check_write(p.writes[1], 0x08, 0x03, 1);
	check_write(p.writes[2], 0x09, 0xFF, 1);
	s.glbrd5 = 8;
	s.sysst = 0x10;
	assert(hes_aw8693x_plan(p.next, HES_AW_OBSERVE, &s, NULL, &p));
	assert(p.next == HES_AW_RTP && !p.count);
	s.sysint = 1;
	assert(hes_aw8693x_plan(p.next, HES_AW_OBSERVE, &s, NULL, &p));
	check_stop(&p, HES_AW_STOPPING);
	s.glbrd5 = 0;
	assert(hes_aw8693x_plan(HES_AW_RTP, HES_AW_OBSERVE, &s, NULL, &p));
	assert(p.next == HES_AW_STANDBY && !p.count);
}

static void test_interlocks(void)
{
	struct hes_aw_plan p;
	struct hes_aw_snapshot s = idle;
	assert(!hes_aw8693x_plan(HES_AW_ACTIVE, HES_AW_PLAY, NULL, &ram, &p));
	assert(!hes_aw8693x_plan(HES_AW_ACTIVE, HES_AW_PLAY, &s, &ram, NULL));
	assert(!hes_aw8693x_plan(HES_AW_ACTIVE, HES_AW_PLAY, &s, NULL, &p));
	assert(!hes_aw8693x_plan(HES_AW_STANDBY, HES_AW_ARM, &s, &rtp, &p));
	assert(!hes_aw8693x_plan(HES_AW_ACTIVE, (enum hes_aw_action)99, &s, NULL, &p));
	assert(!hes_aw8693x_plan((enum hes_aw_state)-1, HES_AW_STOP, &s, NULL, &p));
	for (int i = HES_AW_STANDBY; i <= HES_AW_FAULT; ++i) {
		assert(hes_aw8693x_plan((enum hes_aw_state)i, HES_AW_ARM, &s, NULL, &p) ==
		       (i == HES_AW_STANDBY));
		assert(hes_aw8693x_plan((enum hes_aw_state)i, HES_AW_PLAY, &s, &rtp, &p) ==
		       (i == HES_AW_ACTIVE));
	}
	for (unsigned addr = 0; addr < 256; ++addr) {
		s.addr = addr;
		bool ok = addr == 0x5A || addr == 0x5B;
		assert(hes_aw8693x_plan(HES_AW_ACTIVE, HES_AW_PLAY, &s, &ram, &p) == ok);
		assert(hes_aw8693x_plan(HES_AW_RTP, HES_AW_STOP, &s, NULL, &p) == ok);
		if (!ok)
			assert(!p.count && !p.addr);
	}
	s = idle;
	s.bus = 24;
	assert(!hes_aw8693x_plan(HES_AW_ACTIVE, HES_AW_PLAY, &s, &rtp, &p));
	s = idle;
	s.chip_id = 0xFFFF;
	assert(!hes_aw8693x_plan(HES_AW_ACTIVE, HES_AW_PLAY, &s, &rtp, &p));
	s = idle;
	s.stop_verified = false;
	assert(!hes_aw8693x_plan(HES_AW_STANDBY, HES_AW_ARM, &s, NULL, &p));
	s = idle;
	s.drive_verified = false;
	assert(!hes_aw8693x_plan(HES_AW_ACTIVE, HES_AW_PLAY, &s, &rtp, &p));
	s.glbrd5 = 8;
	assert(hes_aw8693x_plan(HES_AW_RTP, HES_AW_OBSERVE, &s, NULL, &p));
	check_stop(&p, HES_AW_FAULT);
	s = idle;
	s.playcfg1 = 0x10;
	assert(!hes_aw8693x_plan(HES_AW_STANDBY, HES_AW_ARM, &s, NULL, &p));
	s.playcfg1 = 0x2F;
	assert(!hes_aw8693x_plan(HES_AW_ACTIVE, HES_AW_PLAY, &s, &rtp, &p));
	s = idle;
	s.glbrd5 = 7;
	assert(!hes_aw8693x_plan(HES_AW_ACTIVE, HES_AW_PLAY, &s, &rtp, &p));
	assert(hes_aw8693x_plan(HES_AW_RTP, HES_AW_OBSERVE, &s, NULL, &p));
	check_stop(&p, HES_AW_FAULT);
	assert(hes_aw8693x_plan(HES_AW_RAM, HES_AW_ABORT, &s, NULL, &p));
	check_stop(&p, HES_AW_FAULT);
	assert(!hes_aw8693x_plan(HES_AW_FAULT, HES_AW_RECOVER, &s, NULL, &p));
	assert(!p.count && !p.writes[1].bits);
	for (unsigned bit = 1; bit <= 128; bit <<= 1) {
		if (!(bit & 0xE6))
			continue;
		s = idle;
		s.sysst = (uint8_t)bit;
		assert(!hes_aw8693x_plan(HES_AW_ACTIVE, HES_AW_PLAY, &s, &ram, &p));
		assert(!hes_aw8693x_plan(HES_AW_FAULT, HES_AW_RECOVER, &s, NULL, &p));
		s.sysst = 1; /* DONE cannot override a latched fault */
		s.sysint = (uint8_t)bit;
		s.glbrd5 = 8;
		assert(hes_aw8693x_plan(HES_AW_RTP, HES_AW_OBSERVE, &s, NULL, &p));
		check_stop(&p, HES_AW_FAULT);
		assert(hes_aw8693x_plan(p.next, HES_AW_OBSERVE, &idle, NULL, &p));
		assert(p.next == HES_AW_FAULT && !p.count);
		assert(hes_aw8693x_plan(p.next, HES_AW_RECOVER, &idle, NULL, &p));
		assert(p.next == HES_AW_STANDBY && !p.count);
	}
}

#ifdef HES_TEST_GENI_I2C
#include "HesAudioGeniI2c.h"

static void test_geni_framing(void)
{
	uint32_t cmd;
	assert(GENI_FW_REVISION_RO == 0x68 && GENI_SER_M_CLK_CFG == 0x48);
	assert(GENI_M_CMD0 == 0x600 && GENI_M_CMD_CTRL_REG == 0x604);
	assert(GENI_M_IRQ_STATUS == 0x610 && GENI_M_IRQ_CLEAR == 0x618);
	assert(GENI_TX_FIFOn == 0x700 && GENI_RX_FIFOn == 0x780);
	assert(GENI_TX_FIFO_STATUS == 0x800 && GENI_RX_FIFO_STATUS == 0x804);
	assert(GENI_I2C_TX_TRANS_LEN == 0x26C && GENI_I2C_RX_TRANS_LEN == 0x270);
	assert(hes_geni_is_i2c(0x12340356) && !hes_geni_is_i2c(0x0203));
	for (unsigned addr = 0; addr < 128; ++addr) {
		assert(hes_geni_i2c_cmd0(HES_GENI_I2C_WRITE, addr, &cmd));
		assert(cmd == (0x08000000U | addr << 9));
		assert(hes_geni_i2c_cmd0(HES_GENI_I2C_READ, addr, &cmd));
		assert(cmd == (0x10000000U | addr << 9));
	}
	assert(!hes_geni_i2c_cmd0(1, 128, &cmd));
	assert(!hes_geni_i2c_cmd0(2, 0x15A, &cmd));
	assert(!hes_geni_i2c_cmd0(0, 0x5A, &cmd));
	assert(!hes_geni_i2c_cmd0(3, 0x5A, &cmd));
	assert(!hes_geni_i2c_cmd0(1, 0x5A, NULL));

	assert(hes_geni_i2c_decode_irq(0, false) == HES_GENI_PENDING);
	assert(hes_geni_i2c_decode_irq(1, true) == HES_GENI_DONE);
	assert(hes_geni_i2c_decode_irq(1U << 27, true) == HES_GENI_TIMEOUT);
	const struct { unsigned bit; enum hes_geni_result error; } errors[] = {
		{ 1, HES_GENI_CMD_ERROR }, { 3, HES_GENI_CMD_ERROR },
		{ 10, HES_GENI_NACK }, { 12, HES_GENI_BUS_PROTO }, { 13, HES_GENI_ARB_LOST },
		{ 24, HES_GENI_RX_FIFO_UNDERRUN }, { 25, HES_GENI_RX_FIFO_OVERRUN },
		{ 28, HES_GENI_TX_FIFO_UNDERRUN }, { 29, HES_GENI_TX_FIFO_OVERRUN }
	};
	for (size_t i = 0; i < sizeof(errors) / sizeof(errors[0]); ++i)
		assert(hes_geni_i2c_decode_irq((1U << errors[i].bit) | 1U, false) == errors[i].error);
}

struct fake_se {
	uint8_t regs[256], selector, ignore;
	uint32_t fw, clk, dma, irq, tx_len, sent, rx_count, addr;
	unsigned reads, writes, commands, assignments, plays, stops, bursts, aborts;
	uint64_t us;
	bool active, held, stuck_tx, stuck_irq, nack, empty_rx, stuck_play, hot;
};

static const struct fake_se configured = {
	.fw = 0x0301, .clk = 0x11, .addr = 0x5A,
	.regs = {
		[HES_AW_CHIPIDH] = 0x93, [HES_AW_CHIPIDL] = 0x70,
		[HES_AW_PLAYCFG1] = 0x0F, [HES_AW_PLAYCFG3] = 8,
		[HES_AW_F0_H] = 8, [HES_AW_F0_L] = 0xD3, /* 2259 */
		[0x2D] = 8, [0x48] = 0xA0
	}
};

static uint32_t fake_read(void *ctx, uint32_t offset)
{
	struct fake_se *f = ctx;
	++f->reads;
	switch (offset) {
	case GENI_FW_REVISION_RO: return f->fw;
	case GENI_SER_M_CLK_CFG: return f->clk;
	case GENI_IF_DISABLE_RO: return 0;
	case GENI_DMA_MODE_EN: return f->dma;
	case GENI_TX_PACKING_CFG0: case GENI_RX_PACKING_CFG0: return 0x7F8FE;
	case GENI_TX_PACKING_CFG1: case GENI_RX_PACKING_CFG1: return 0xFFEFE;
	case GENI_STATUS: return f->active;
	case GENI_TX_FIFO_STATUS: return f->stuck_tx && f->active;
	case GENI_RX_FIFO_STATUS: return f->rx_count;
	case GENI_M_IRQ_STATUS: return f->irq;
	case GENI_RX_FIFOn:
		assert(f->rx_count == 1 && f->selector != HES_AW_PLAYCFG4);
		f->rx_count = 0;
		return f->regs[f->selector];
	default: assert(0); return 0;
	}
}

static void fake_tx(struct fake_se *f, uint32_t word)
{
	assert(f->active && f->sent < f->tx_len);
	if (!f->sent)
		f->selector = (uint8_t)word;
	if (f->tx_len == 1) {
		assert(f->held && word == f->selector);
	} else if (f->tx_len == 2) {
		const uint8_t reg = f->selector, value = (uint8_t)(word >> 8);
		assert(!f->held && word <= UINT16_MAX);
		++f->assignments;
		if (reg != f->ignore)
			f->regs[reg] = value;
		if (reg == HES_AW_PLAYCFG4) {
			assert(value == 1);
			if ((f->regs[HES_AW_PLAYCFG3] & 3) == 3) {
				++f->stops;
				f->regs[HES_AW_GLBRD5] = 0;
			} else {
				assert(f->regs[HES_AW_PLAYCFG3] == 9);
				assert(f->regs[HES_AW_PLAYCFG2] <= 0x20 && f->stops == 1);
				++f->plays;
				f->regs[HES_AW_GLBRD5] = 8;
			}
		}
	} else {
		assert(!f->held && f->selector == 0x32 && f->tx_len == 289);
		assert(f->plays == 1 && !f->bursts);
		if (f->sent + 4 >= f->tx_len) {
			++f->bursts;
			if (!f->stuck_play)
				f->regs[HES_AW_GLBRD5] = 0;
			if (f->hot)
				f->regs[HES_AW_SYSST] = 2;
		}
	}
	f->sent += 4;
	if (f->sent >= f->tx_len && !f->stuck_irq) {
		f->irq = f->nack ? 0x409U : 1U;
		f->active = false;
	}
}

static void fake_write(void *ctx, uint32_t offset, uint32_t value)
{
	struct fake_se *f = ctx;
	++f->writes;
	switch (offset) {
	case GENI_I2C_TX_TRANS_LEN:
		assert(!f->held);
		f->tx_len = value;
		f->sent = 0;
		break;
	case GENI_I2C_RX_TRANS_LEN:
		assert(f->held && value == 1);
		break;
	case GENI_M_CMD0:
		assert(!f->active && !f->irq);
		++f->commands;
		if (f->held) {
			assert(value == (0x10000000U | f->addr << 9));
			f->held = false;
			f->rx_count = !f->empty_rx;
			f->irq = 0x08000001U;
		} else {
			f->held = f->tx_len == 1;
			assert(value == (0x08000000U | f->addr << 9 | (f->held ? 4U : 0U)));
			f->active = true;
		}
		break;
	case GENI_TX_FIFOn: fake_tx(f, value); break;
	case GENI_M_IRQ_CLEAR:
		assert(value == f->irq);
		f->irq = 0;
		break;
	case GENI_M_CMD_CTRL_REG:
		assert(f->active && value == 2);
		++f->aborts;
		f->active = false;
		f->irq = 1U << 5;
		break;
	default: assert(0);
	}
}

static void fake_delay(void *ctx, uint32_t us)
{
	((struct fake_se *)ctx)->us += us;
}

static uint64_t fake_now(void *ctx)
{
	return ((struct fake_se *)ctx)->us;
}

static void test_geni_io(void)
{
	struct fake_se f = configured;
	struct hes_geni_i2c io = { HES_FS_BUS, &f, fake_read, fake_write, fake_delay, fake_now };
	uint8_t value = 0xBC;
	for (unsigned a = 0x50; a <= 0x51; ++a) {
		for (unsigned reg = 0; reg <= 255; ++reg) {
			assert(hes_geni_i2c_write_reg8(&io, a, reg, 1) == HES_GENI_REFUSED);
			assert(hes_geni_i2c_read_reg8(&io, a, reg, &value) == HES_GENI_REFUSED);
		}
		assert(hes_geni_aw_buzz(&io, a) == HES_GENI_REFUSED);
	}
	assert(hes_geni_i2c_write_reg8(&io, 0x5A, 7, 1) == HES_GENI_REFUSED);
	io.bus = HES_WCD_BUS;
	assert(hes_geni_i2c_write_reg8(&io, HES_WCD_ADDR, 7, 1) == HES_GENI_REFUSED);
	io.bus = HES_AW_BUS;
	assert(hes_geni_i2c_write_reg8(&io, 0x50, 7, 1) == HES_GENI_REFUSED);
	assert(hes_geni_i2c_write_reg8(&io, 0x15A, 7, 1) == HES_GENI_REFUSED);
	assert(hes_geni_i2c_write_reg8(&io, 0x5A, 0x107, 1) == HES_GENI_REFUSED);
	assert(hes_geni_i2c_write_reg8(&io, 0x5A, 7, 0x21) == HES_GENI_REFUSED);
	assert(hes_geni_i2c_read_reg8(&io, 0x5A, 0, NULL) == HES_GENI_REFUSED);
	assert(!f.reads && !f.writes && value == 0xBC);

	f.fw = 0x0100;
	assert(hes_geni_aw_buzz(&io, f.addr) == HES_GENI_NOT_READY);
	f.fw = configured.fw;
	f.clk = 0;
	assert(hes_geni_i2c_read_reg8(&io, f.addr, 1, &value) == HES_GENI_NOT_READY);
	f.clk = 1;
	f.dma = 1;
	assert(hes_geni_i2c_write_reg8(&io, f.addr, 7, 1) == HES_GENI_NOT_READY);
	f.dma = 0;
	f.irq = 1;
	assert(hes_geni_i2c_write_reg8(&io, f.addr, 7, 1) == HES_GENI_NOT_READY);
	assert(!f.writes);
	f = configured;
	uint16_t id;
	assert(hes_geni_aw_chip_id(&io, f.addr, &id) == HES_GENI_DONE && id == 0x9370);
	assert(f.commands == 4 && !f.assignments && f.selector == 0x58);
	assert(hes_geni_i2c_write_reg8(&io, f.addr, 7, 32) == HES_GENI_DONE && f.regs[7] == 32);
	f.empty_rx = true;
	assert(hes_geni_i2c_read_reg8(&io, f.addr, 1, &value) == HES_GENI_RX_FIFO_UNDERRUN);
	f.nack = true;
	assert(hes_geni_i2c_read_reg8(&io, f.addr, 1, &value) == HES_GENI_NACK);
	assert(value == 0xBC && !f.irq);
	for (unsigned i = 0; i < 2; ++i) {
		f = configured;
		f.stuck_tx = i == 0;
		f.stuck_irq = i != 0;
		assert(hes_geni_i2c_write_reg8(&io, f.addr, 7, 1) == HES_GENI_TIMEOUT);
		assert(f.us > 0 && f.us < 10000 && f.aborts == 1 && !f.irq && f.commands == 1);
	}
}

static void test_geni_buzz(void)
{
	struct fake_se f = configured;
	const struct hes_geni_i2c io = { HES_AW_BUS, &f, fake_read, fake_write, fake_delay, fake_now };
	const uint8_t unsafe[][2] = {
		{ HES_AW_CHIPIDL, 0 }, { HES_AW_PLAYCFG1, 0x10 }, { HES_AW_PLAYCFG1, 0x20 },
		{ HES_AW_PLAYCFG3, 0x14 }, { HES_AW_GLBRD5, 7 }, { HES_AW_SYSST, 0x20 },
		{ HES_AW_SYSINT, 4 }, { HES_AW_F0_H, 0 }, { 0x2D, 0x88 }, { 0x46, 1 },
		{ 0x46, 0x20 }, { 0x47, 0x80 }, { 0x48, 0 }
	};
	for (size_t i = 0; i < sizeof(unsafe) / sizeof(unsafe[0]); ++i) {
		f = configured;
		f.regs[unsafe[i][0]] = unsafe[i][1];
		assert(hes_geni_aw_buzz(&io, f.addr) == HES_GENI_REFUSED);
		assert(!f.assignments && !f.bursts);
	}
	f = configured;
	f.ignore = HES_AW_PLAYCFG3;
	assert(hes_geni_aw_buzz(&io, f.addr) != HES_GENI_DONE);
	assert(!f.stops && !f.plays && !f.bursts);
	f = configured;
	f.ignore = HES_AW_PLAYCFG2;
	assert(hes_geni_aw_buzz(&io, f.addr) != HES_GENI_DONE);
	assert(!f.plays && !f.bursts);
	f = configured;
	f.addr = 0x5B;
	f.regs[HES_AW_CHIPIDL] = 0x80;
	assert(hes_geni_aw_buzz(&io, f.addr) == HES_GENI_DONE);
	assert(f.plays == 1 && f.stops == 1 && f.bursts == 1 && f.us < 60000);
	f = configured;
	f.stuck_play = true;
	assert(hes_geni_aw_buzz(&io, f.addr) == HES_GENI_TIMEOUT);
	assert(f.plays == 1 && f.stops == 2 && f.bursts == 1 && f.us < 60000);
	f = configured;
	f.hot = true;
	assert(hes_geni_aw_buzz(&io, f.addr) == HES_GENI_VERIFY_FAILED);
	assert(f.plays == 1 && f.stops == 2 && f.bursts == 1);
}
#endif

int main(void)
{
	test_wiring();
	test_fs_reads();
	test_status();
	test_aw_math();
	test_descriptors();
	test_playback();
	test_interlocks();
#ifdef HES_TEST_GENI_I2C
	test_geni_framing();
	test_geni_io();
	test_geni_buzz();
#endif
	puts("HES-W00 audio/haptics protocol tests passed");
	return 0;
}
