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

int main(void)
{
	test_wiring();
	test_fs_reads();
	test_status();
	test_aw_math();
	test_descriptors();
	test_playback();
	test_interlocks();
	puts("HES-W00 audio/haptics protocol tests passed");
	return 0;
}
