/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "HesAudioHapticsHw.h"
#include "HesAudioRouteProto.h"
#include "HesAw8693xProto.h"
#include "HesFs192xProbe.h"
#include "HesLpassClockProto.h"
#include "HesWcd939xProto.h"

/* The fixed CI link line omits both new objects. Provide weak test-only
 * definitions so that CI runs the same assertions. Explicitly linked
 * protocol objects supply the strong definitions in the full build. */
#ifdef __GNUC__
#pragma weak hes_lpass_link_running
#pragma weak hes_audio_route_check
#pragma weak hes_pcm_format_valid
#pragma weak hes_swr_stream_valid
#pragma weak hes_pcm_produce
#pragma weak hes_pcm_consume
#include "HesLpassClockProto.c"
#include "HesAudioRouteProto.c"
#endif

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
	assert(HES_WCD_SWR_RX_BASE == 0x06AD0000 && HES_WCD_SWR_TX_BASE == 0x07630000);
}

struct fake_gates {
	uint32_t expected[3], values[3];
	unsigned reads, fail_at;
};

static bool read_gate(void *ctx, uint32_t pa, uint32_t *value)
{
	struct fake_gates *g = ctx;
	const unsigned i = g->reads++;
	assert(i < 3 && pa == g->expected[i]);
	*value = g->values[i];
	return g->reads != g->fail_at;
}

static void test_lpass(void)
{
	/* Synthetic callback keys only. A zero status with CLK_OFF clear is
	 * distinct from an unconfigured address. */
	const struct hes_lpass_clocks clocks = { 4, 8, 12, 16 };
	const uint32_t bases[] = { HES_WCD_SWR_RX_BASE, HES_WCD_SWR_TX_BASE };
	struct fake_gates g = {0};
	assert(HES_AUDIO_GCC_CLK_OFF == 0x80000000U);
	assert(!hes_lpass_link_running(NULL, bases[0], read_gate, &g));
	assert(!hes_lpass_link_running(&clocks, bases[0], NULL, &g));
	assert(!hes_lpass_link_running(&clocks, 0, read_gate, &g));
	assert(!hes_lpass_link_running(&clocks, HES_LPASS_RX_BASE, read_gate, &g));
	assert(!hes_lpass_link_running(&clocks, bases[1] + 4, read_gate, &g));
	assert(!hes_lpass_link_running(&clocks, UINT32_MAX, read_gate, &g));
	assert(!g.reads);

	for (unsigned tx = 0; tx < 2; ++tx) {
		const uint32_t base = bases[tx];
		const struct fake_gates on = {
			.expected = { 4, 8, tx ? 16U : 12U }, .values = { 0, 1, 0x7FFFFFFF }
		};
		struct hes_lpass_clocks aliased = clocks;
		aliased.swr_tx_cbcr = aliased.swr_rx_cbcr;
		g = on;
		assert(!hes_lpass_link_running(&aliased, base, read_gate, &g) && !g.reads);
		g = on;
		assert(hes_lpass_link_running(&clocks, base, read_gate, &g) && g.reads == 3);
		struct hes_lpass_clocks link = clocks;
		if (tx)
			link.swr_rx_cbcr = 0;
		else
			link.swr_tx_cbcr = 0;
		g = on;
		assert(hes_lpass_link_running(&link, base, read_gate, &g) && g.reads == 3);
		for (unsigned i = 0; i < 3; ++i) {
			struct hes_lpass_clocks bad = link;
			uint32_t *required[] = {
				&bad.aon_cbcr, &bad.core_cbcr, tx ? &bad.swr_tx_cbcr : &bad.swr_rx_cbcr
			};
			const uint32_t invalid[] = {
				0, UINT32_MAX, on.expected[i] + 1, on.expected[i] + 2, on.expected[(i + 1) % 3]
			};
			g = on;
			for (size_t j = 0; j < sizeof(invalid) / sizeof(invalid[0]); ++j) {
				*required[i] = invalid[j];
				assert(!hes_lpass_link_running(&bad, base, read_gate, &g));
				assert(!g.reads);
			}
			g = on;
			g.values[i] = 0x80000000U;
			assert(!hes_lpass_link_running(&link, base, read_gate, &g) && g.reads == i + 1);
			g = on;
			g.values[i] = UINT32_MAX;
			assert(!hes_lpass_link_running(&link, base, read_gate, &g) && g.reads == i + 1);
			g = on;
			g.fail_at = i + 1;
			assert(!hes_lpass_link_running(&link, base, read_gate, &g) && g.reads == i + 1);
		}
	}
}

static void test_routes(void)
{
	assert(hes_audio_route_check(HES_AUDIO_ROUTE_FS192X_SPEAKER, NULL) ==
	       HES_AUDIO_ROUTE_BLOCKED_SAFETY);
	assert(hes_audio_route_check(HES_AUDIO_ROUTE_USB_AUDIO, NULL) == HES_AUDIO_ROUTE_INVALID);
	for (unsigned flags = 0; flags < 32; ++flags) {
		const struct hes_audio_route_state state = {
			.usb_ready = flags & 1U, .a2dp_ready = flags & 2U,
			.wcd_headphone_ready = flags & 4U, .swr_rx_ready = flags & 8U,
			.blocked = flags & 16U
		};
		assert(hes_audio_route_check(HES_AUDIO_ROUTE_FS192X_SPEAKER, &state) ==
		       HES_AUDIO_ROUTE_BLOCKED_SAFETY);
		assert(hes_audio_route_check((enum hes_audio_route)0, &state) == HES_AUDIO_ROUTE_INVALID);
		assert(hes_audio_route_check((enum hes_audio_route)-1, &state) == HES_AUDIO_ROUTE_INVALID);
		const struct { enum hes_audio_route route; unsigned needs; } paths[] = {
			{ HES_AUDIO_ROUTE_USB_AUDIO, 1 }, { HES_AUDIO_ROUTE_BT_A2DP, 2 },
			{ HES_AUDIO_ROUTE_WCD939X_HEADPHONE, 12 }
		};
		for (size_t i = 0; i < sizeof(paths) / sizeof(paths[0]); ++i) {
			const bool ready = (flags & paths[i].needs) == paths[i].needs;
			const enum hes_audio_route_status expected = state.blocked ?
				HES_AUDIO_ROUTE_BLOCKED_SAFETY : (ready ? HES_AUDIO_ROUTE_OK : HES_AUDIO_ROUTE_NOT_READY);
			assert(hes_audio_route_check(paths[i].route, &state) == expected);
		}
	}
}

static void test_streams(void)
{
	const struct hes_pcm_format mono = { 48000, 16, 1 }, stereo = { 48000, 24, 2 };
	const struct hes_swr_dp pair[] = { { 1, 1 }, { 14, 2 } };
	assert(!hes_pcm_format_valid(NULL));
	assert(!hes_swr_stream_valid(NULL, pair, 1));
	assert(!hes_swr_stream_valid(&mono, NULL, 1));
	assert(!hes_swr_stream_valid(&mono, pair, 0));
	assert(!hes_swr_stream_valid(&mono, pair, 2));
	assert(!hes_swr_stream_valid(&stereo, pair, SIZE_MAX));
	assert(hes_swr_stream_valid(&mono, pair, 1));
	assert(!hes_swr_stream_valid(&stereo, pair, 1));
	assert(hes_swr_stream_valid(&stereo, pair, 2));
	const struct hes_pcm_format invalid[] = {
		{ 0, 16, 1 }, { 44100, 16, 1 }, { 47999, 24, 2 }, { 48001, 24, 2 },
		{ 96000, 24, 2 }, { UINT32_MAX, 16, 1 }, { 48000, 0, 1 }, { 48000, 8, 1 },
		{ 48000, 20, 2 }, { 48000, 32, 2 }, { 48000, 0x110, 1 },
		{ 48000, 16, 0 }, { 48000, 16, 3 }, { 48000, 24, UINT32_MAX }
	};
	for (size_t i = 0; i < sizeof(invalid) / sizeof(invalid[0]); ++i) {
		assert(!hes_pcm_format_valid(&invalid[i]));
		assert(!hes_swr_stream_valid(&invalid[i], pair, 1));
	}
	for (uint32_t bits = 16; bits <= 24; bits += 8) {
		for (uint32_t channels = 1; channels <= 2; ++channels) {
			const struct hes_pcm_format pcm = { 48000, bits, channels };
			assert(hes_pcm_format_valid(&pcm));
			for (uint32_t p = 0; p <= 16; ++p) {
				for (uint32_t mask = 0; mask <= UINT8_MAX; ++mask) {
					const struct hes_swr_dp dp = { p, mask };
					const bool valid = p >= 1 && p <= 14 && mask == (channels == 1 ? 1U : 3U);
					assert(hes_swr_stream_valid(&pcm, &dp, 1) == valid);
				}
			}
		}
	}
	const struct hes_swr_dp bad_second[] = {
		{ 0, 2 }, { 1, 2 }, { 15, 2 }, { UINT32_MAX, 2 }, { 2, 0 }, { 2, 1 },
		{ 2, 3 }, { 2, 4 }, { 2, 0x102 }, { 2, UINT32_MAX }
	};
	for (size_t i = 0; i < sizeof(bad_second) / sizeof(bad_second[0]); ++i) {
		const struct hes_swr_dp split[] = { pair[0], bad_second[i] };
		assert(!hes_swr_stream_valid(&stereo, split, 2));
	}
}

static void check_ring(struct hes_pcm_ring r, uint32_t frames)
{
	/* Independent widened reference for both cursors and occupancy. */
	const struct hes_pcm_ring before = r;
	const uint64_t total = (uint64_t)before.used + frames;
	const bool over = total > before.capacity;
	assert(hes_pcm_produce(&r, frames) == (over ? HES_PCM_RING_OVERRUN : HES_PCM_RING_OK));
	assert(r.capacity == before.capacity && r.read_pos == before.read_pos);
	assert(r.used == (over ? before.used : total));
	assert(r.write_pos == (over ? before.write_pos :
	       ((uint64_t)before.write_pos + frames) % before.capacity));

	r = before;
	const bool under = frames > before.used;
	assert(hes_pcm_consume(&r, frames) == (under ? HES_PCM_RING_UNDERRUN : HES_PCM_RING_OK));
	assert(r.capacity == before.capacity && r.write_pos == before.write_pos);
	assert(r.used == (under ? before.used : before.used - frames));
	assert(r.read_pos == (under ? before.read_pos :
	       ((uint64_t)before.read_pos + frames) % before.capacity));
}

static void test_pcm_ring(void)
{
	assert(hes_pcm_produce(NULL, 0) == HES_PCM_RING_INVALID);
	assert(hes_pcm_consume(NULL, 1) == HES_PCM_RING_INVALID);
	const struct hes_pcm_ring invalid[] = {
		{ 0, 0, 0, 0 }, { 4, 4, 0, 0 }, { 4, 0, 4, 0 },
		{ 4, 0, 1, 5 }, { 4, 0, 0, 1 }, { 4, 3, 2, 4 }
	};
	for (size_t i = 0; i < sizeof(invalid) / sizeof(invalid[0]); ++i) {
		struct hes_pcm_ring r = invalid[i];
		assert(hes_pcm_produce(&r, 1) == HES_PCM_RING_INVALID);
		assert(hes_pcm_consume(&r, 1) == HES_PCM_RING_INVALID);
		assert(r.capacity == invalid[i].capacity && r.used == invalid[i].used);
		assert(r.read_pos == invalid[i].read_pos && r.write_pos == invalid[i].write_pos);
	}
	for (uint32_t cap = 1; cap <= 9; ++cap) {
		for (uint32_t pos = 0; pos < cap; ++pos) {
			for (uint32_t used = 0; used <= cap; ++used) {
				const struct hes_pcm_ring r = { cap, pos, (pos + used) % cap, used };
				for (uint32_t n = 0; n <= cap + 1; ++n)
					check_ring(r, n);
				check_ring(r, UINT32_MAX);
			}
		}
	}
	const uint32_t max = UINT32_MAX;
	struct hes_pcm_ring r = { max, max - 1, max - 1, 0 };
	check_ring(r, max);
	assert(hes_pcm_produce(&r, max) == HES_PCM_RING_OK);
	assert(r.used == max && r.write_pos == max - 1);
	check_ring(r, max);
	assert(hes_pcm_consume(&r, max - 2) == HES_PCM_RING_OK);
	assert(r.used == 2 && r.read_pos == max - 3);
	check_ring(r, max - 2);
	check_ring(r, max - 1);
	assert(hes_pcm_produce(&r, 2) == HES_PCM_RING_OK && r.write_pos == 1);
	assert(hes_pcm_consume(&r, 4) == HES_PCM_RING_OK && r.read_pos == 1 && !r.used);
}

struct fake_swr {
	uint64_t id;
	uint32_t version, status, slot;
	unsigned reads, fail_at;
	bool detach;
};

static bool swr_read(void *ctx, uint32_t off, uint32_t *value)
{
	struct fake_swr *s = ctx;
	if (++s->reads == s->fail_at)
		return false;
	if (off == 0)
		*value = s->version;
	else if (off == 0x1090)
		*value = s->detach && s->reads > 2 ? 0 : s->status;
	else if (off == 0x530 + 8 * s->slot)
		*value = (uint32_t)s->id;
	else if (off == 0x534 + 8 * s->slot)
		*value = (uint32_t)(s->id >> 32);
	else
		assert(0); /* No other offsets, including FIFOs. */
	return true;
}

static void test_wcd(void)
{
	const struct fake_swr sink = {
		.id = HES_WCD_SWR_RX_ID, .version = 0x02000000, .status = 1U << 2, .slot = 1
	};
	struct fake_swr f = sink;
	struct hes_wcd939x_link rx, tx;
	assert(!hes_wcd939x_read_link(HES_FS_SE_BASE, swr_read, &f, &rx));
	assert(!hes_wcd939x_read_link(HES_WCD_SWR_RX_BASE, NULL, &f, &rx));
	assert(!hes_wcd939x_read_link(HES_WCD_SWR_RX_BASE, swr_read, NULL, &rx));
	assert(!hes_wcd939x_read_link(HES_WCD_SWR_RX_BASE, swr_read, &f, NULL));
	assert(!f.reads);
	for (unsigned i = 1; i <= 5; ++i) {
		f = sink;
		f.fail_at = i; /* Clock lost before this load. */
		assert(!hes_wcd939x_read_link(HES_WCD_SWR_RX_BASE, swr_read, &f, &rx));
		assert(f.reads == i && !rx.device_id && !rx.ports);
	}
	f = sink;
	f.version = UINT32_MAX;
	assert(!hes_wcd939x_read_link(HES_WCD_SWR_RX_BASE, swr_read, &f, &rx) && f.reads == 1);
	f = sink;
	f.status = 3U << 2;
	assert(!hes_wcd939x_read_link(HES_WCD_SWR_RX_BASE, swr_read, &f, &rx) && f.reads == 2);
	f = sink;
	f.detach = true;
	assert(!hes_wcd939x_read_link(HES_WCD_SWR_RX_BASE, swr_read, &f, &rx));
	f = sink;
	assert(!hes_wcd939x_read_link(HES_WCD_SWR_TX_BASE, swr_read, &f, &tx));
	assert(hes_wcd939x_read_link(HES_WCD_SWR_RX_BASE, swr_read, &f, &rx));
	f = (struct fake_swr){
		.id = HES_WCD_SWR_TX_ID, .version = 0x01070000, .status = 2U << 22, .slot = 11
	};
	assert(hes_wcd939x_read_link(HES_WCD_SWR_TX_BASE, swr_read, &f, &tx));
	assert(rx.port_count == 6 && rx.ports[5].master_port == 9);
	assert(tx.port_count == 4 && tx.ports[1].master_mask == 12);

	struct hes_wcd939x_identity codec = { 0x9395, 0x0101 };
	struct hes_wcd939x_snapshot s = { 3, 0x0E, &codec, &rx, &tx };
	assert(hes_wcd939x_snapshot_valid(&s));
	const char expected[] = "WCD939x i2c=3@0e id=9395 rev=0101"
	                        " rx=e01170224@06ad0000 swrm=02000000 ports=6"
	                        " tx=e01170223@07630000 swrm=01070000 ports=4";
	char buf[160];
	assert(!hes_wcd939x_format(&s, NULL, sizeof(buf)));
	for (size_t cap = 0; cap <= sizeof(expected) + 1; ++cap) {
		memset(buf, '!', sizeof(buf));
		const size_t n = hes_wcd939x_format(&s, buf, cap);
		assert(n == (cap ? sizeof(expected) - 1 : 0));
		if (cap) {
			const size_t used = cap <= n ? cap - 1 : n;
			assert(!memcmp(buf, expected, used) && !buf[used]);
		}
		assert(buf[cap] == '!');
	}
	assert(!hes_wcd939x_snapshot_valid(NULL));
	assert(!hes_wcd939x_format(NULL, buf, sizeof(buf)) && !buf[0]);
	codec.device_id = 0x19395;
	assert(!hes_wcd939x_snapshot_valid(&s));
	codec.device_id = 0x9390;
	assert(hes_wcd939x_snapshot_valid(&s));
	codec.revision = UINT32_MAX;
	assert(!hes_wcd939x_format(&s, buf, sizeof(buf)) && !buf[0]);
	codec.revision = 0;
	assert(!hes_wcd939x_snapshot_valid(&s));
	s.codec = NULL;
	s.addr = 0x10E;
	assert(!hes_wcd939x_snapshot_valid(&s));
	s.addr = HES_WCD_ADDR;
	s.bus = HES_FS_BUS;
	assert(!hes_wcd939x_snapshot_valid(&s));
	s.bus = HES_WCD_BUS;
	s.rx = &tx;
	assert(!hes_wcd939x_snapshot_valid(&s));
	s.rx = &rx;
	tx.device_id ^= UINT64_C(1) << 40;
	assert(!hes_wcd939x_snapshot_valid(&s));
	s.tx = NULL;
	rx.port_count = SIZE_MAX;
	assert(!hes_wcd939x_snapshot_valid(&s));
	rx.port_count = 6;
	struct hes_wcd939x_port bad[6];
	memcpy(bad, rx.ports, sizeof(bad));
	rx.ports = bad;
	assert(hes_wcd939x_snapshot_valid(&s));
	bad[2] = bad[1];
	assert(!hes_wcd939x_snapshot_valid(&s));
	rx.ports = NULL;
	assert(!hes_wcd939x_snapshot_valid(&s));
	s.rx = NULL;
	assert(hes_wcd939x_format(&s, buf, sizeof(buf)));
	assert(!strcmp(buf, "WCD939x i2c=3@0e id=? rev=? rx=? tx=?"));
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

static void test_schedule(void)
{
	const unsigned both = HES_AW_RIGHT | HES_AW_LEFT;
	struct hes_aw_schedule s;
	assert(!hes_aw8693x_schedule(both, HES_AW_SOFT, 1, 1, NULL));
	for (unsigned mask = 1; mask <= both; ++mask) {
		for (unsigned id = HES_AW_TRIANGLE; id <= HES_AW_DECAY; ++id) {
			assert(hes_aw8693x_schedule(mask, id, 1, 1, &s));
			assert(s.channel_mask == mask && s.waveform_id == id);
			assert(s.wave.mode == HES_AW_RTP && s.wave.samples == 24 && s.wave.plays == 1);
			assert(s.wave.gain == 1 && s.wave.duration_ms == 1 && s.wave.content_verified);
		}
	}
	const uint32_t invalid[][4] = {
		{ 0, 0, 1, 1 }, { 4, 0, 1, 1 }, { 7, 0, 1, 1 }, { UINT32_MAX, 0, 1, 1 },
		{ both, HES_AW_DECAY + 1, 1, 1 }, { both, UINT32_MAX, 1, 1 },
		{ both, 0, 0, 1 }, { both, 0, 33, 1 }, { both, 0, UINT32_MAX, 1 },
		{ both, 0, 1, 0 }, { both, 0, 1, 61 }, { both, 0, 1, UINT32_MAX }
	};
	for (size_t i = 0; i < sizeof(invalid) / sizeof(invalid[0]); ++i) {
		const uint32_t *a = invalid[i];
		assert(hes_aw8693x_schedule(both, HES_AW_DECAY, 32, 60, &s));
		assert(s.wave.samples == 1440 && s.wave.gain == 32 && hes_aw8693x_wave_valid(&s.wave));
		assert(!hes_aw8693x_schedule(a[0], a[1], a[2], a[3], &s));
		assert(!s.channel_mask && !s.waveform_id && !s.wave.samples && !s.wave.content_verified);
	}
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
	uint32_t fw, clk, dma, irq, tx_len, expected_tx_len, sent, rx_count, addr;
	unsigned reads, writes, commands, assignments, plays, stops, bursts, aborts;
	uint64_t us;
	bool active, held, stuck_tx, stuck_irq, nack, nack_other, empty_rx, stuck_play, hot;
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
		const uint32_t want_len = f->expected_tx_len ? f->expected_tx_len : 289U;
		assert(!f->held && f->selector == 0x32 && f->tx_len == want_len);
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
			if (f->nack_other && ((value >> 9) & 0x7FU) != f->addr) {
				assert(value == (0x08000000U | (value & (0x7FU << 9)) | (f->tx_len == 1 ? 4U : 0U)));
				f->held = false;
				f->active = false;
				f->irq = 0x409U;
				break;
			}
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

static void test_geni_stereo(void)
{
	/* Dual-address check reusing fake_se behavior for 0x5A (right) and 0x5B (left). */
	struct fake_se right = configured;
	struct fake_se left = configured;
	left.addr = 0x5B;
	left.regs[HES_AW_CHIPIDL] = 0x80;
	const struct hes_geni_i2c io_r = { HES_AW_BUS, &right, fake_read, fake_write, fake_delay, fake_now };
	const struct hes_geni_i2c io_l = { HES_AW_BUS, &left, fake_read, fake_write, fake_delay, fake_now };
	/* Reject out-of-range parameters before any bus I/O. */
	assert(hes_geni_aw_play(&io_r, 0, HES_AW_SOFT, 16, 20) == HES_GENI_REFUSED);
	assert(hes_geni_aw_play(&io_r, HES_AW_RIGHT, HES_AW_SOFT, 33, 20) == HES_GENI_REFUSED);
	assert(hes_geni_aw_play(&io_r, HES_AW_RIGHT, HES_AW_SOFT, 16, 61) == HES_GENI_REFUSED);
	assert(hes_geni_aw_play(&io_r, HES_AW_RIGHT, HES_AW_DECAY + 1, 16, 20) == HES_GENI_REFUSED);
	assert(!right.writes && !right.reads);
	/* Single-motor SOFT and DECAY waves succeed cleanly. */
	right.expected_tx_len = 20U * 24U + 1U;
	left.expected_tx_len = 30U * 24U + 1U;
	assert(hes_geni_aw_play(&io_r, HES_AW_RIGHT, HES_AW_SOFT, 16, 20) == HES_GENI_DONE);
	assert(right.plays == 1 && right.bursts == 1 && right.stops == 1);
	assert(hes_geni_aw_play(&io_l, HES_AW_LEFT, HES_AW_DECAY, 24, 30) == HES_GENI_DONE);
	assert(left.plays == 1 && left.bursts == 1 && left.stops == 1);
	/* Stereo request where second motor (0x5B) is missing/NACKs fails closed before any play. */
	right = configured;
	right.nack_other = true;
	assert(hes_geni_aw_play(&io_r, HES_AW_RIGHT | HES_AW_LEFT, HES_AW_SOFT, 16, 20) == HES_GENI_NACK);
	assert(right.plays == 0 && right.bursts == 0);
}
#endif

int main(void)
{
	test_wiring();
	test_lpass();
	test_routes();
	test_streams();
	test_pcm_ring();
	test_wcd();
	test_fs_reads();
	test_status();
	test_aw_math();
	test_descriptors();
	test_schedule();
	test_playback();
	test_interlocks();
#ifdef HES_TEST_GENI_I2C
	test_geni_framing();
	test_geni_io();
	test_geni_buzz();
	test_geni_stereo();
#endif
	puts("HES-W00 audio/haptics protocol tests passed");
	return 0;
}
