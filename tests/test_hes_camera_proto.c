/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#include <assert.h>
#include <stdio.h>

#include "HesCameraHw.h"
#include "HesCameraProto.h"

/* ---- Gates, pads and IDs ---- */

static void test_gates(void)
{
	assert(!hes_cam_gate_offset_valid(0, 0x1000));
	assert(!hes_cam_gate_offset_valid(2, 0x1000));
	assert(hes_cam_gate_offset_valid(0xFFC, 0x1000));
	assert(!hes_cam_gate_offset_valid(0x1000, 0x1000));
	assert(!hes_cam_gate_offset_valid(UINT32_MAX - 3, 0x1000));
	assert(!hes_cam_gate_offset_valid(4, 0));

	assert(hes_cam_branch_running(1));
	assert(!hes_cam_branch_running(0) && !hes_cam_branch_running(0x80000001U));
	assert(!hes_cam_branch_running(UINT32_MAX));
	assert(hes_cam_voted_branch_running(0) && !hes_cam_voted_branch_running(UINT32_MAX));
	assert(hes_cam_gdsc_on(0x80000000U));
	assert(!hes_cam_gdsc_on(0) && !hes_cam_gdsc_on(UINT32_MAX));

	assert(hes_cam_reset_released(0x240, 3));
	assert(!hes_cam_reset_released(0x240, 0)); /* driven low */
	assert(!hes_cam_reset_released(0x240, 2)); /* pad does not follow */
	assert(!hes_cam_reset_released(0x040, 3)); /* input */
	assert(!hes_cam_reset_released(0x244, 3)); /* not a GPIO */
	assert(hes_cam_bus_pin_idle(0x44, 1));
	assert(!hes_cam_bus_pin_idle(0x44, 0) && !hes_cam_bus_pin_idle(0x40, 1));
	assert(!hes_cam_bus_pin_idle(UINT32_MAX, UINT32_MAX));
}

static void test_ids(void)
{
	struct hes_cam_id_request req = { 0x36, 2, 0x300B };
	assert(hes_cam_id_request_valid(&req) && !hes_cam_id_request_valid(NULL));
	for (unsigned addr = 0; addr < 256; ++addr) {
		req.addr = (uint8_t)addr; /* includes EEPROM 0x50 and actuator 0x18 */
		assert(hes_cam_id_request_valid(&req) == (addr == 0x36));
	}
	req.addr = 0x36;
	for (unsigned len = 0; len < 256; ++len) {
		req.len = (uint8_t)len;
		assert(hes_cam_id_request_valid(&req) == (len == 1 || len == 2));
	}
	req.len = 2;
	unsigned allowed = 0;
	for (uint32_t reg = 0; reg <= UINT16_MAX; ++reg) {
		req.reg = (uint16_t)reg;
		allowed += hes_cam_id_request_valid(&req);
	}
	assert(allowed == HES_CAM_ID_REG_COUNT);

	const uint8_t d[] = { 0x56, 0x75 }, zero[] = { 0, 0 }, ones[] = { 0xFF, 0xFF };
	uint16_t id = 0xBEEF;
	assert(!hes_cam_decode_id(zero, 2, &id) && !hes_cam_decode_id(ones, 2, &id));
	assert(!hes_cam_decode_id(zero, 1, &id) && !hes_cam_decode_id(ones, 1, &id));
	assert(!hes_cam_decode_id(NULL, 2, &id) && !hes_cam_decode_id(d, 2, NULL));
	assert(!hes_cam_decode_id(d, 0, &id) && !hes_cam_decode_id(d, 3, &id));
	assert(id == 0xBEEF);
	assert(hes_cam_decode_id(d, 1, &id) && id == 0x56);
	assert(hes_cam_decode_id(d, 2, &id) && id == 0x5675);

	const struct hes_cam_id_match *m = hes_cam_find_id(0x300B, 0x5675);
	assert(m && strstr(m->name, "reference"));
	assert(!hes_cam_find_id(0x0000, 0x5675)); /* right ID, wrong register */
	assert(!hes_cam_find_id(0x300B, 0x1234));
}

static void test_cci_plan(void)
{
	struct hes_cam_reg8 seq[HES_CCI_PLAN_WORDS] = {{0x1234, 0xAB}, {0xFFFF, 0xFF}};
	uint32_t words[HES_CCI_PLAN_WORDS] = {0};
	assert(hes_cci_plan_reg8(1, 0x36, seq, 2, words, 4) == 4);
	assert(words[0] == 0x361 && words[1] == 0xAB341239 && words[2] == 0xFFFFFF39);
	assert(words[3] == 0x108);
	assert(hes_cci_plan_reg8(1, 0x36, seq, HES_CCI_PLAN_WORDS - 2, words, HES_CCI_PLAN_WORDS)
	       == HES_CCI_PLAN_WORDS);
	words[0] = 0xBEEF;
	assert(!hes_cci_plan_reg8(1, 0x36, seq, 2, words, 3));
	assert(!hes_cci_plan_reg8(1, 0x36, seq, HES_CCI_PLAN_WORDS - 1, words, SIZE_MAX));
	assert(!hes_cci_plan_reg8(1, 0x36, seq, SIZE_MAX, words, SIZE_MAX));
	assert(!hes_cci_plan_reg8(1, 0x36, seq, 0, words, 8));
	assert(!hes_cci_plan_reg8(0, 0x36, seq, 1, words, 8));
	assert(!hes_cci_plan_reg8(1, 0x136, seq, 1, words, 8));
	assert(!hes_cci_plan_reg8(1, 0x50, seq, 1, words, 8));
	assert(!hes_cci_plan_reg8(1, 0x36, NULL, 1, words, 8));
	assert(!hes_cci_plan_reg8(1, 0x36, seq, 1, NULL, 8));
	seq[1].value = 256;
	assert(!hes_cci_plan_reg8(1, 0x36, seq, 2, words, 8));
	seq[1].value = 1;
	seq[1].reg = 65536;
	assert(!hes_cci_plan_reg8(1, 0x36, seq, 2, words, 8));
	assert(words[0] == 0xBEEF);
}

static void test_dphy(void)
{
	struct hes_cam_mode m = {4, 10, 320000000, 400000000};
	struct hes_cam_dphy d;
	assert(hes_cam_dphy_timing(1, &m, &d));
	assert(d.phy == 1 && d.lane_mask == 0x1F && d.lane_bps == 800000000);
	assert(d.hs_settle_ns == 125 && d.clk_settle_ns == 198);
	assert(!hes_cam_dphy_timing(2, &m, &d));
	assert(!hes_cam_dphy_timing(4, NULL, &d) && !hes_cam_dphy_timing(4, &m, NULL));
	m.pixel_hz++;
	assert(!hes_cam_dphy_timing(1, &m, &d)); /* payload exceeds capacity by 10 bps */
	m = (struct hes_cam_mode){1, 8, 10000000, 40000000};
	assert(hes_cam_dphy_timing(4, &m, &d) && d.hs_settle_ns == 215 && d.lane_mask == 3);
	m.link_hz = 1250000000;
	assert(hes_cam_dphy_timing(4, &m, &d) && d.hs_settle_ns == 119);
	const struct hes_cam_mode bad[] = {
		{0, 8, 1, 40000000}, {5, 8, 1, 40000000}, {1, 0, 1, 40000000},
		{1, 9, 1, 40000000}, {1, 16, 0, 40000000}, {4, 16, UINT64_MAX, 40000000},
		{1, 8, 1, 0}, {1, 8, 1, 39999999}, {1, 8, 1, UINT64_MAX}, {1, 8, 1, 1250000001}
	};
	for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); ++i)
		assert(!hes_cam_dphy_timing(1, &bad[i], &d));
}

static void test_prep(void)
{
	struct hes_cam_prep p;
	const struct hes_cam_mode m = {2, 10, 120000000, 400000000};
	assert(!hes_cam_prep_begin(&p, HES_CAM_REAR, false) && p.stage == HES_CAM_BLOCKED);
	assert(!hes_cam_prep_begin(&p, (enum hes_cam_route)2, true));
	assert(!hes_cam_prep_plan(&p, true, &m));
	for (unsigned i = 0; i < 2; ++i) {
		enum hes_cam_route route = i ? HES_CAM_FRONT : HES_CAM_REAR;
		assert(hes_cam_prep_begin(&p, route, true));
		assert(hes_cam_prep_id(&p, HES_CAM_TIMEOUT, 0, 0) == HES_CAM_FAILED);
		assert(hes_cam_prep_id(&p, HES_CAM_OK, 0x300B, 0x5675) == HES_CAM_FAILED);
		assert(!hes_cam_prep_plan(&p, true, &m));
		assert(hes_cam_prep_begin(&p, route, true));
		assert(hes_cam_prep_id(&p, HES_CAM_OK, 0x300B, 0x5675) == HES_CAM_IDENTIFIED);
		assert(!hes_cam_prep_plan(&p, false, &m) && p.stage == HES_CAM_BLOCKED);
		assert(hes_cam_prep_begin(&p, route, true));
		assert(hes_cam_prep_id(&p, HES_CAM_NACK, 0x300B, 0) == HES_CAM_PROBING);
		assert(hes_cam_prep_id(&p, HES_CAM_OK, 0, 0x1234) == HES_CAM_PROBING);
		assert(!hes_cam_prep_plan(&p, true, &m));
		assert(hes_cam_prep_id(&p, HES_CAM_OK, 0x16, 0x355) == HES_CAM_IDENTIFIED);
		assert(hes_cam_prep_plan(&p, true, &m) && p.stage == HES_CAM_PLANNED);
		assert(p.timing.phy == (i ? 4U : 1U));
		if (i)
			assert(!p.cci_words && p.se8[0] == 1 && !p.se8[1] && !p.se8[2]);
		else
			assert(p.cci_words == 3 && p.cci[1] == 0x139 && !p.se8[0]);
		assert(!hes_cam_prep_plan(&p, true, &m));
	}
}

/* ---- Fake controllers ---- */

enum fault { FAULT_NONE, FAULT_NACK, FAULT_ERROR, FAULT_TIMEOUT };

struct fake_bus {
	uint32_t regs[0x1000 / 4];
	uint32_t queue[16];
	unsigned queued, writes, delays, transfers, ctrl;
	enum fault fault;
	uint32_t sent_reg, sent_addr, id, cmd;
};

static void fake_delay(void *ctx, uint32_t us)
{
	struct fake_bus *f = ctx;
	assert(us > 0);
	++f->delays;
}

static uint32_t cci_read32(void *ctx, uint32_t off)
{
	struct fake_bus *f = ctx;
	assert(off < 0x1000 && (off & 3) == 0);
	if (off == 0x504)
		return f->queued;
	return f->regs[off / 4];
}

static void cci_write32(void *ctx, uint32_t off, uint32_t v)
{
	struct fake_bus *f = ctx;
	++f->writes;
	switch (off) {
	case 0xC08:
		f->regs[0xC0C / 4] &= ~v;
		break;
	case 0xC00:
		assert(v == 1);
		break;
	case 0x510:
		assert(f->queued < 16);
		f->queue[f->queued++] = v;
		break;
	case 0x500:
		assert(v == f->queued);
		break;
	case 0x008:
		assert(v == 1U << 2 && f->queued == 3); /* master 1, queue 0 */
		assert((f->queue[0] & 0xF) == 1 && f->queue[2] == 0x108);
		f->sent_addr = f->queue[0] >> 4;
		++f->transfers;
		if (f->fault == FAULT_NACK)
			f->regs[0xC0C / 4] |= 1U << 29;
		else if (f->fault == FAULT_ERROR)
			f->regs[0xC0C / 4] |= 1U << 17;
		else if (f->fault == FAULT_NONE) {
			const uint32_t c = f->queue[1];
			f->regs[0xC0C / 4] |= 1U << 16;
			if ((c & 0xF) == 9) {
				assert((c >> 4 & 0xF) == 2);
				f->sent_reg = (c >> 8 & 0xFF) << 8 | (c >> 16 & 0xFF);
			} else {
				assert((c & 0xF) == 10);
				f->regs[0xC0C / 4] |= 1U << 12;
				f->regs[0x21C / 4] = 1;
				f->regs[0x218 / 4] = 0x6D | (f->id >> 8 & 0xFF) << 8 | (f->id & 0xFF) << 16;
			}
		}
		f->queued = 0;
		break;
	default:
		assert(!"unexpected CCI write");
	}
}

static struct fake_bus cci_ready(void)
{
	struct fake_bus f = { .id = 0x5675 };
	f.regs[0] = 0x10060000;
	f.regs[0x200 / 4] = 0x00260038;
	f.regs[0xC04 / 4] = 0x7FFFFFFF;
	return f;
}

static void test_cci(void)
{
	struct fake_bus f = cci_ready();
	const struct hes_cam_io io = { &f, cci_read32, cci_write32, fake_delay };
	struct hes_cam_id_request req = { 0x36, 2, 0x300B };
	uint16_t id = 0;
	assert(hes_cci_read_id(&io, 1, &req, &id) == HES_CAM_OK && id == 0x5675);
	assert(f.sent_addr == 0x36 && f.sent_reg == 0x300B && f.transfers == 2);
	assert(f.regs[0xC0C / 4] == 0);

	f = cci_ready();
	req.len = 1;
	assert(hes_cci_read_id(&io, 1, &req, &id) == HES_CAM_OK && id == 0x56);
	req.len = 2;

	const struct { enum fault fault; enum hes_cam_result rc; } cases[] = {
		{ FAULT_NACK, HES_CAM_NACK }, { FAULT_ERROR, HES_CAM_BUS_ERROR }, { FAULT_TIMEOUT, HES_CAM_TIMEOUT }
	};
	for (unsigned i = 0; i < 3; ++i) {
		f = cci_ready();
		f.fault = cases[i].fault;
		assert(hes_cci_read_id(&io, 1, &req, &id) == cases[i].rc);
		assert(f.transfers == 1 && f.delays <= 2000);
	}
	f = cci_ready();
	f.id = 0xFFFF;
	assert(hes_cci_read_id(&io, 1, &req, &id) == HES_CAM_BAD_ID);

	/* Not configured: nothing may be written. */
	const struct { uint32_t off, value; } broken[] = {
		{ 0, 0 }, { 0, UINT32_MAX }, { 0x200, 0 }, { 0xC04, 0 }, { 0x21C, 1 }
	};
	for (unsigned i = 0; i < sizeof(broken) / sizeof(broken[0]); ++i) {
		f = cci_ready();
		f.regs[broken[i].off / 4] = broken[i].value;
		assert(hes_cci_read_id(&io, 1, &req, &id) == HES_CAM_NOT_READY && f.writes == 0);
	}
	f = cci_ready();
	f.queued = 1;
	assert(hes_cci_read_id(&io, 1, &req, &id) == HES_CAM_NOT_READY && f.writes == 0);

	f = cci_ready();
	assert(hes_cci_read_id(NULL, 1, &req, &id) == HES_CAM_REFUSED);
	assert(hes_cci_read_id(&io, 2, &req, &id) == HES_CAM_REFUSED);
	assert(hes_cci_read_id(&io, 1, NULL, &id) == HES_CAM_REFUSED);
	assert(hes_cci_read_id(&io, 1, &req, NULL) == HES_CAM_REFUSED);
	req.addr = 0x50;
	assert(hes_cci_read_id(&io, 1, &req, &id) == HES_CAM_REFUSED && f.writes == 0);
}

static uint32_t se_read32(void *ctx, uint32_t off)
{
	struct fake_bus *f = ctx;
	assert(off < 0x1000 && (off & 3) == 0);
	return f->regs[off / 4];
}

static void se_raise(struct fake_bus *f)
{
	static const uint32_t irq[] = { 1U << 0, 1U << 0 | 1U << 10, 1U << 13, 0 };
	f->regs[0x610 / 4] |= irq[f->fault];
	++f->transfers;
}

static void se_write32(void *ctx, uint32_t off, uint32_t v)
{
	struct fake_bus *f = ctx;
	++f->writes;
	switch (off) {
	case 0x618:
		f->regs[0x610 / 4] &= ~v;
		break;
	case 0x26C:
		assert(v == 2);
		break;
	case 0x270:
		assert(v == 1 || v == 2);
		break;
	case 0x600:
		f->cmd = v >> 27;
		f->sent_addr = v >> 9 & 0x7F;
		if (f->cmd == 1) {
			assert(v & 4); /* repeated start follows */
		} else {
			assert(f->cmd == 2 && !(v & 4));
			f->regs[0x804 / 4] = 1;
			f->regs[0x780 / 4] = (f->id >> 8 & 0xFF) | (f->id & 0xFF) << 8;
			se_raise(f);
		}
		break;
	case 0x700:
		assert(f->cmd == 1);
		f->sent_reg = (v & 0xFF) << 8 | (v >> 8 & 0xFF);
		se_raise(f);
		break;
	case 0x604:
		++f->ctrl;
		if (v == 2)
			f->regs[0x610 / 4] |= 1U << 5; /* only the abort works */
		break;
	default:
		assert(!"unexpected SE write");
	}
}

static struct fake_bus se_ready(void)
{
	struct fake_bus f = { .id = 0x08A8 };
	f.regs[0x048 / 4] = 1;
	f.regs[0x068 / 4] = 0x0301;
	f.regs[0x260 / 4] = f.regs[0x284 / 4] = 0x7F8FE;
	f.regs[0x264 / 4] = f.regs[0x288 / 4] = 0xFFEFE;
	return f;
}

static void test_se(void)
{
	struct fake_bus f = se_ready();
	const struct hes_cam_io io = { &f, se_read32, se_write32, fake_delay };
	const struct hes_cam_id_request req = { 0x36, 2, 0x03F0 };
	uint16_t id = 0;
	assert(hes_se_read_id(&io, &req, &id) == HES_CAM_OK && id == 0x08A8);
	assert(f.sent_addr == 0x36 && f.sent_reg == 0x03F0 && f.transfers == 2 && f.ctrl == 0);

	f = se_ready();
	f.fault = FAULT_NACK;
	assert(hes_se_read_id(&io, &req, &id) == HES_CAM_NACK && f.transfers == 1);
	f = se_ready();
	f.fault = FAULT_ERROR;
	assert(hes_se_read_id(&io, &req, &id) == HES_CAM_BUS_ERROR);
	f = se_ready();
	f.fault = FAULT_TIMEOUT;
	assert(hes_se_read_id(&io, &req, &id) == HES_CAM_TIMEOUT && f.ctrl == 2 && f.delays <= 6000);

	const struct { uint32_t off, value; } broken[] = {
		{ 0x068, 0x0101 }, { 0x068, UINT32_MAX }, { 0x040, 1 }, { 0x048, 0 }, { 0x258, 1 },
		{ 0x260, 0 }, { 0x264, 0 }, { 0x284, 0 }, { 0x288, 0 }, { 0x800, 1 }, { 0x804, 1 }
	};
	for (unsigned i = 0; i < sizeof(broken) / sizeof(broken[0]); ++i) {
		f = se_ready();
		f.regs[broken[i].off / 4] = broken[i].value;
		assert(hes_se_read_id(&io, &req, &id) == HES_CAM_NOT_READY && f.writes == 0);
	}
	f = se_ready();
	assert(hes_se_read_id(NULL, &req, &id) == HES_CAM_REFUSED);
	assert(hes_se_read_id(&io, NULL, &id) == HES_CAM_REFUSED);
	assert(hes_se_read_id(&io, &req, NULL) == HES_CAM_REFUSED && f.writes == 0);
}

/* ---- Flash LED ---- */

struct fake_spmi {
	uint8_t regs[256];
	unsigned reads, writes, delays, slept_ms, lit_writes;
	unsigned fail_write;      /* 1-based index of the write that fails */
	bool fail_lands;          /* the failing write still reaches the PMIC */
	unsigned fail_read;
	bool stuck_on;            /* channel enable can not be cleared */
	uint8_t corrupt_reg;      /* reads back wrong */
};

static int spmi_read(void *ctx, uint32_t ppid, uint8_t reg, uint8_t *value)
{
	struct fake_spmi *s = ctx;
	assert(ppid == 0x1EE);
	if (++s->reads == s->fail_read)
		return -5;
	*value = s->regs[reg];
	if (s->corrupt_reg && reg == s->corrupt_reg)
		*value ^= 1;
	return 0;
}

static int spmi_write(void *ctx, uint32_t ppid, uint8_t reg, uint8_t value)
{
	struct fake_spmi *s = ctx;
	assert(ppid == 0x1EE && reg >= 0x3E && reg <= 0x4E);
	const bool fail = ++s->writes == s->fail_write;
	if (!fail || s->fail_lands) {
		if (!(s->stuck_on && reg == HES_FLASH_CHANNEL_EN && value == 0))
			s->regs[reg] = value;
		if (reg == HES_FLASH_CHANNEL_EN && value != 0)
			++s->lit_writes;
	}
	return fail ? -5 : 0;
}

static void spmi_delay(void *ctx, uint32_t ms)
{
	struct fake_spmi *s = ctx;
	assert(ms <= HES_FLASH_TORCH_MAX_MS);
	assert((s->regs[HES_FLASH_CHANNEL_EN] & 0xF) != 0 && s->regs[HES_FLASH_MODULE_EN] == 0x80);
	++s->delays;
	s->slept_ms += ms;
}

static struct fake_spmi spmi_ready(void)
{
	struct fake_spmi s = { .reads = 0 };
	s.regs[1] = 2;
	s.regs[4] = 0x18;
	s.regs[5] = 0x07;
	s.regs[6] = 0x11;
	s.regs[7] = 0x22;
	s.regs[9] = 0x33;
	return s;
}

static bool is_off(const struct fake_spmi *s)
{
	return (s->regs[HES_FLASH_CHANNEL_EN] & 0xF) == 0 && (s->regs[HES_FLASH_MODULE_EN] & 0x80) == 0;
}

static void test_policy(void)
{
	assert(HES_FLASH_TORCH_MAX_MA == 100 && HES_FLASH_TORCH_MAX_MS == 200);
	assert(HES_FLASH_PPID == 0x1EE);
	struct hes_flash_request r = { HES_FLASH_MODE_TORCH, 0x9, 100, 200 };
	assert(hes_flash_validate_request(&r) && !hes_flash_validate_request(NULL));
	for (uint32_t ma = 0; ma <= 2100; ++ma) {
		r.current_ma = ma;
		assert(hes_flash_validate_request(&r) == (ma >= 10 && ma <= 100));
	}
	r.current_ma = UINT32_MAX;
	assert(!hes_flash_validate_request(&r));
	r.current_ma = 100;
	for (uint32_t ms = 0; ms <= 1300; ++ms) {
		r.duration_ms = ms;
		assert(hes_flash_validate_request(&r) == (ms >= 1 && ms <= 200));
	}
	r.duration_ms = UINT32_MAX;
	assert(!hes_flash_validate_request(&r));
	r.duration_ms = 200;
	for (uint32_t mode = 0; mode < 256; ++mode) {
		r.mode = mode;
		assert(hes_flash_validate_request(&r) == (mode == HES_FLASH_MODE_TORCH));
	}
	r.mode = HES_FLASH_MODE_FLASH;
	r.current_ma = 10;
	r.duration_ms = 1;
	assert(!hes_flash_validate_request(&r));
	r.mode = HES_FLASH_MODE_TORCH;
	r.current_ma = 100;
	for (uint32_t mask = 0; mask < 256; ++mask) {
		r.channels = mask;
		assert(hes_flash_validate_request(&r) == (mask >= 1 && mask <= 15));
	}
	r.channels = 0x80000001U;
	assert(!hes_flash_validate_request(&r));
}

static void test_sequences(void)
{
	struct hes_flash_write w[HES_FLASH_ON_WRITES];
	assert(hes_flash_off_sequence(NULL, 99) == 0);
	assert(hes_flash_off_sequence(w, HES_FLASH_OFF_WRITES - 1) == 0);
	assert(hes_flash_off_sequence(w, HES_FLASH_ON_WRITES) == HES_FLASH_OFF_WRITES);
	assert(w[0].reg == HES_FLASH_CHANNEL_EN && w[1].reg == HES_FLASH_MODULE_EN);
	for (unsigned i = 0; i < HES_FLASH_OFF_WRITES; ++i)
		assert(w[i].value == 0);

	/* The programmed total never exceeds the request, for any valid request. */
	for (uint32_t mask = 1; mask < 16; ++mask) {
		for (uint32_t ma = 1; ma <= 100; ++ma) {
			for (uint32_t ms = 1; ms <= 200; ms += 7) {
				const struct hes_flash_request r = { HES_FLASH_MODE_TORCH, mask, ma, ms };
				const size_t n = hes_flash_on_sequence(&r, w, HES_FLASH_ON_WRITES);
				assert((n != 0) == hes_flash_validate_request(&r));
				uint32_t total = 0;
				for (size_t i = 0; i < n; ++i) {
					if (w[i].reg >= 0x42 && w[i].reg <= 0x45)
						total += (w[i].value + 1U) * 5U;
					if (w[i].reg >= 0x3E && w[i].reg <= 0x41) {
						const uint32_t hw = ((w[i].value & 0x7FU) + 1U) * 10U;
						assert((w[i].value & 0x80) && hw >= ms && hw < ms + 10);
					}
				}
				assert(total <= ma);
				if (n) {
					assert(total > 0 && w[0].reg == HES_FLASH_IRESOLUTION && w[0].value == 0);
					assert(w[n - 1].reg == HES_FLASH_CHANNEL_EN && w[n - 1].value == mask);
					assert(w[n - 2].reg == HES_FLASH_MODULE_EN);
				}
			}
		}
	}
	const struct hes_flash_request r = { HES_FLASH_MODE_TORCH, 0xF, 100, 200 };
	assert(hes_flash_on_sequence(&r, w, HES_FLASH_ON_WRITES) == HES_FLASH_ON_WRITES);
	assert(hes_flash_on_sequence(&r, w, HES_FLASH_ON_WRITES - 1) == 0);
	assert(hes_flash_on_sequence(&r, NULL, 99) == 0);
}

static void test_census(void)
{
	struct fake_spmi s = spmi_ready();
	const struct hes_spmi_ops ops = { &s, spmi_read, NULL, NULL };
	struct hes_flash_census c;
	assert(hes_flash_read_census(&ops, 0x1EE, &c));
	assert(c.type == 0x18 && c.subtype == 7 && c.revision == 2 && c.supported);
	assert(c.status[0] == 0x11 && c.status[1] == 0x22 && c.status[2] == 0x33);
	assert(s.reads == 6 && s.writes == 0);
	for (unsigned i = 1; i <= 6; ++i) {
		s = spmi_ready();
		s.fail_read = i;
		assert(!hes_flash_read_census(&ops, 0x1EE, &c));
	}
	s = spmi_ready();
	s.regs[5] = 4;
	assert(hes_flash_read_census(&ops, 0x1EE, &c) && !c.supported);
	const struct hes_spmi_ops none = { &s, NULL, NULL, NULL };
	assert(!hes_flash_read_census(NULL, 0x1EE, &c) && !hes_flash_read_census(&none, 0x1EE, &c));
	assert(!hes_flash_read_census(&ops, 0x1EE, NULL));
	const uint8_t raw[6] = { 0x18, 7, 1, 0, 0, 0 };
	assert(!hes_flash_decode_census(NULL, 6, &c) && !hes_flash_decode_census(raw, 5, &c));
	assert(!hes_flash_decode_census(raw, 6, NULL) && hes_flash_decode_census(raw, 6, &c));
}

static void test_pulse(void)
{
	struct fake_spmi s = spmi_ready();
	const struct hes_spmi_ops ops = { &s, spmi_read, spmi_write, spmi_delay };
	struct hes_flash_request r = { HES_FLASH_MODE_TORCH, 0x9, 40, 100 };
	assert(hes_flash_torch_pulse(&ops, 0x1EE, &r) == HES_FLASH_OK);
	assert(s.delays == 1 && s.slept_ms == 100 && s.lit_writes == 1 && is_off(&s));
	const unsigned total_writes = s.writes, total_reads = s.reads;

	/* Any single failed write, landed or not, ends with the LED off. */
	for (unsigned i = 1; i <= total_writes; ++i) {
		for (unsigned lands = 0; lands < 2; ++lands) {
			s = spmi_ready();
			s.fail_write = i;
			s.fail_lands = lands != 0;
			const enum hes_flash_result rc = hes_flash_torch_pulse(&ops, 0x1EE, &r);
			assert(rc == HES_FLASH_OK || rc == HES_FLASH_WRITE_ERROR);
			assert(is_off(&s));
			if (rc != HES_FLASH_OK)
				assert(s.delays == 0);
		}
	}
	/* The write that enables the channels, specifically. */
	s = spmi_ready();
	s.fail_write = HES_FLASH_OFF_WRITES + 9; /* 1 + 2 * 3 setup, module, channels */
	s.fail_lands = true;
	assert(hes_flash_torch_pulse(&ops, 0x1EE, &r) == HES_FLASH_WRITE_ERROR);
	assert(s.lit_writes == 1 && s.delays == 0 && is_off(&s));

	for (unsigned i = 1; i <= total_reads; ++i) {
		s = spmi_ready();
		s.fail_read = i;
		(void)hes_flash_torch_pulse(&ops, 0x1EE, &r);
		assert(is_off(&s));
	}
	s = spmi_ready();
	s.corrupt_reg = HES_FLASH_IRESOLUTION;
	assert(hes_flash_torch_pulse(&ops, 0x1EE, &r) == HES_FLASH_VERIFY_ERROR);
	assert(s.lit_writes == 0 && is_off(&s));

	s = spmi_ready();
	s.stuck_on = true;
	assert(hes_flash_torch_pulse(&ops, 0x1EE, &r) == HES_FLASH_OFF_FAILED && !is_off(&s));
	assert(!hes_flash_turn_off(&ops, 0x1EE));

	/* Refusals and foreign peripherals cause no write. */
	s = spmi_ready();
	s.regs[4] = 0x21;
	assert(hes_flash_torch_pulse(&ops, 0x1EE, &r) == HES_FLASH_UNSUPPORTED && s.writes == 0);
	s = spmi_ready();
	r.current_ma = 101;
	assert(hes_flash_torch_pulse(&ops, 0x1EE, &r) == HES_FLASH_REFUSED);
	r.current_ma = 40;
	r.duration_ms = 201;
	assert(hes_flash_torch_pulse(&ops, 0x1EE, &r) == HES_FLASH_REFUSED);
	r.duration_ms = 100;
	r.mode = HES_FLASH_MODE_FLASH;
	assert(hes_flash_torch_pulse(&ops, 0x1EE, &r) == HES_FLASH_REFUSED);
	r.mode = HES_FLASH_MODE_TORCH;
	assert(hes_flash_torch_pulse(&ops, 0x1EE, NULL) == HES_FLASH_REFUSED);
	assert(hes_flash_torch_pulse(NULL, 0x1EE, &r) == HES_FLASH_REFUSED);
	const struct hes_spmi_ops partial = { &s, spmi_read, spmi_write, NULL };
	assert(hes_flash_torch_pulse(&partial, 0x1EE, &r) == HES_FLASH_REFUSED);
	assert(!hes_flash_turn_off(NULL, 0x1EE));
	assert(s.reads == 0 && s.writes == 0);
}

int main(void)
{
	test_gates();
	test_ids();
	test_cci_plan();
	test_dphy();
	test_prep();
	test_cci();
	test_se();
	test_policy();
	test_sequences();
	test_census();
	test_pulse();
	puts("hes camera proto: all tests passed");
	return 0;
}
