/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#include "HesWcn7850Hw.h"
#include "HesWcn7850Proto.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

#define COUNT(a) (sizeof(a) / sizeof((a)[0]))

static void
test_pci(void)
{
	uint8_t buf[65] = {0};
	uint8_t *cfg = buf + 1; /* synthetic, unaligned type 0 header */
	cfg[0] = 0xcb;
	cfg[1] = 0x17;
	cfg[2] = 0x07;
	cfg[3] = 0x11;
	cfg[8] = 0x41;
	cfg[10] = 0x80;
	cfg[11] = 0x02;
	assert(hes_wcn_pci_header(cfg, 64));
	cfg[14] = 0x80;
	assert(hes_wcn_pci_header(cfg, 64));
	for (size_t n = 0; n < 64; ++n)
		assert(!hes_wcn_pci_header(cfg, n));
	assert(!hes_wcn_pci_header(NULL, 64));
	cfg[14] = 1;
	assert(!hes_wcn_pci_header(cfg, 64));
	cfg[14] = 0;
	cfg[2] = 0x0e; /* Peach */
	assert(!hes_wcn_pci_header(cfg, 64));
	cfg[2] = 7;
	cfg[0] = 0xff;
	assert(!hes_wcn_pci_header(cfg, 64));
	cfg[0] = 0xcb;
	cfg[10] = 0;
	assert(!hes_wcn_pci_header(cfg, 64));
	memset(cfg, 0xff, 64);
	assert(!hes_wcn_pci_header(cfg, 64));

	struct hes_wcn_bar bar;
	const uint64_t base = 0x40400000;
	assert(hes_wcn_bar0(0xffe00000, 0, base, &bar));
	assert(bar.low == base && bar.high == 0 && bar.size == 0x200000 && !bar.wide);
	assert(hes_wcn_bar0(0xffe00004, UINT32_MAX, base, &bar));
	assert(bar.low == base + 4 && bar.high == 0 && bar.wide && bar.size == 0x200000);
	assert(hes_wcn_bar0(0xfffff000, 0, 0x405ff000, &bar));
	assert(bar.size == 4096);
	const uint32_t bad[] = { 0, 4, UINT32_MAX, 0xffe00001, 0xffe00002,
		0xffe00006, 0xffe00008, 0xffd00000, 0xffc00000, 0xfffff800, 0xffe10000 };
	for (size_t i = 0; i < COUNT(bad); ++i)
		assert(!hes_wcn_bar0(bad[i], UINT32_MAX, base, &bar));
	assert(!hes_wcn_bar0(0xffe00004, 0, base, &bar));
	assert(!hes_wcn_bar0(0xffe00000, 0, base + 1, &bar));
	assert(!hes_wcn_bar0(0xffe00000, 0, 0x40600000, &bar));
	assert(!hes_wcn_bar0(0xffe00000, 0, 0x40200000, &bar));
	assert(!hes_wcn_bar0(0xffe00000, 0, UINT64_MAX - 0x1fffff, &bar));
	assert(!hes_wcn_bar0(0xffe00000, 0, base, NULL));
	assert(bar.size == 4096);
}

static void
test_translation(void)
{
	struct hes_wcn_atu a;
	const uint64_t cfg = HES_WCN_DM_CORE_BASE + 0x100000;
	assert(hes_wcn_iatu(HES_WCN_OUTBOUND, 0, HES_WCN_CFG0, cfg, 0x01000000, 4096, &a));
	assert(a.offset == 0 && a.ctrl1 == 4 && a.ctrl2 == 0x80000000);
	assert(a.base_high == 4 && a.base_low == 0x100000 && a.limit == 0x100fff);
	assert(a.target_low == 0x01000000 && a.target_high == 0);
	assert(hes_wcn_iatu(HES_WCN_OUTBOUND, 1, HES_WCN_MEM, 0x40400000,
	                    0x40400000, 0x200000, &a));
	assert(a.offset == 0x200 && !a.ctrl1 && a.limit == 0x405fffff);
	assert(hes_wcn_iatu(HES_WCN_INBOUND, 7, HES_WCN_MEM, 0x98000000,
	                    UINT64_C(0x123456000), 0x3000, &a));
	assert(a.offset == 0xf00 && a.ctrl2 == 0x80000000 && a.limit == 0x98002fff);
	assert(a.target_high == 1 && a.target_low == 0x23456000);
	assert(!hes_wcn_iatu(HES_WCN_INBOUND, 0, HES_WCN_CFG0, cfg, 0x01000000, 4096, &a));
	assert(!hes_wcn_iatu(HES_WCN_OUTBOUND, 0, HES_WCN_CFG0, cfg, 0, 4096, &a));
	assert(!hes_wcn_iatu(HES_WCN_OUTBOUND, 0, HES_WCN_CFG0, cfg, 0x01000000, 8192, &a));
	assert(!hes_wcn_iatu(HES_WCN_OUTBOUND, 0, 5, cfg, 0, 4096, &a));
	assert(!hes_wcn_iatu(2, 0, HES_WCN_MEM, 0, 0, 4096, &a));
	assert(!hes_wcn_iatu(0, 8, HES_WCN_MEM, 0, 0, 4096, &a));
	assert(!hes_wcn_iatu(0, UINT32_MAX, HES_WCN_MEM, 0, 0, 4096, &a));
	assert(!hes_wcn_iatu(0, 0, HES_WCN_MEM, 0, 0, 4096, NULL));
	assert(!hes_wcn_iatu(0, 0, HES_WCN_MEM, 0, 0, 0, &a));
	assert(!hes_wcn_iatu(0, 0, HES_WCN_MEM, 1, 0, 4096, &a));
	assert(!hes_wcn_iatu(0, 0, HES_WCN_MEM, 0, 1, 4096, &a));
	assert(!hes_wcn_iatu(0, 0, HES_WCN_MEM, 0, 0, 4097, &a));
	const uint64_t top = UINT64_MAX - 4095;
	assert(!hes_wcn_iatu(0, 0, HES_WCN_MEM, top, 0, 8192, &a));
	assert(!hes_wcn_iatu(0, 0, HES_WCN_MEM, 0, top, 8192, &a));
	assert(!hes_wcn_iatu(0, 0, HES_WCN_MEM, 0xfffff000, 0, 8192, &a));
	assert(hes_wcn_iatu(0, 0, HES_WCN_MEM, top, 0, 4096, &a));
	assert(a.limit == UINT32_MAX);

	assert(hes_wcn_iova_span(0x98000000, 0x18000000));
	assert(hes_wcn_iova_span(0xafffffff, 1));
	assert(!hes_wcn_iova_span(0x97ffffff, 1));
	assert(!hes_wcn_iova_span(0x98000000, 0));
	assert(!hes_wcn_iova_span(0xafffffff, 2));
	assert(!hes_wcn_iova_span(HES_WCN_IPA_IOVA, 1));
	assert(!hes_wcn_iova_span(0x98000000, UINT64_MAX));
}

static void
test_mhi_ring(void)
{
	enum hes_wcn_mhi_state state;
	for (unsigned i = 0; i <= 7; ++i) {
		assert(hes_wcn_mhi_state((i << 8) | 1, &state));
		assert((unsigned)state == i);
	}
	assert(hes_wcn_mhi_state(0x204, &state) && state == HES_MHI_SYS_ERR);
	assert(hes_wcn_mhi_state(0xff00, &state) && state == HES_MHI_SYS_ERR);
	assert(!hes_wcn_mhi_state(0x800, &state));
	assert(!hes_wcn_mhi_state(UINT32_MAX, &state));
	assert(!hes_wcn_mhi_state(0, NULL));

	struct hes_wcn_post post;
	struct hes_wcn_ring r = { 0x98000000, 64, 0, 0 };
	for (r.rp = 0; r.rp < 64; ++r.rp) {
		for (r.wp = 0; r.wp < 64; ++r.wp) {
			uint32_t next = (r.wp + 1) % 64;
			assert(hes_wcn_mhi_post(&r, &post) == (next != r.rp));
			if (next != r.rp) {
				assert(post.slot == r.base + 16 * r.wp);
				assert(post.next_wp == next && post.doorbell == r.base + 16 * next);
			}
		}
	}
	r.wp = 0;
	assert(!hes_wcn_mhi_post(&r, &post)); /* rp out of bounds */
	r.rp = 0;
	r.wp = 64;
	assert(!hes_wcn_mhi_post(&r, &post));
	r.wp = 0;
	assert(!hes_wcn_mhi_post(&r, NULL));
	assert(!hes_wcn_mhi_post(NULL, &post));
	r.base += 16;
	assert(!hes_wcn_mhi_post(&r, &post));
	r.base = 0;
	assert(!hes_wcn_mhi_post(&r, &post));
	r.base = 0x98000000;
	for (r.entries = 0; r.entries < 4; ++r.entries)
		assert(hes_wcn_mhi_post(&r, &post) == (r.entries == 2));

	uint32_t db;
	assert(hes_wcn_mhi_db_offset(0x800, 20, 128, 0x200000, &db) && db == 0x8a0);
	assert(hes_wcn_mhi_db_offset(0xff0, 1, 2, 0x1000, &db) && db == 0xff8);
	assert(!hes_wcn_mhi_db_offset(0xff0, 2, 2, 0x1000, &db));
	assert(!hes_wcn_mhi_db_offset(0xff0, 1, 2, 0xfff, &db));
	assert(!hes_wcn_mhi_db_offset(0xff4, 0, 1, 0x1000, &db));
	assert(!hes_wcn_mhi_db_offset(0, 0, 1, 0x1000, &db));
	assert(!hes_wcn_mhi_db_offset(8, 0, 0, 0x1000, &db));
	assert(!hes_wcn_mhi_db_offset(8, 0, 1, 0x1000, NULL));
	assert(!hes_wcn_mhi_db_offset(8, UINT32_MAX - 1, UINT32_MAX, UINT32_MAX, &db));
	assert(!hes_wcn_mhi_db_offset(0xfffffff8, 0, 1, UINT32_MAX, &db));
}

static void
test_mhi_records(void)
{
	uint8_t bytes[46], *p = bytes + 1;
	memset(bytes, 0xcc, sizeof(bytes));
	struct hes_wcn_ring r = { 0x98000000, 64, 0, 0 };
	const uint8_t ctx[44] = {
		1,2,0,0, 1,0,0,0, 1,0,0,0,
		0,0,0,0x98, 0,0,0,0, 0,4,0,0, 0,0,0,0,
		0,0,0,0x98, 0,0,0,0, 0,0,0,0x98, 0,0,0,0
	};
	assert(!hes_wcn_mhi_channel(NULL, 44, 20, &r));
	assert(!hes_wcn_mhi_channel(p, 44, 20, NULL));
	assert(!hes_wcn_mhi_channel(p, 43, 20, &r));
	assert(!hes_wcn_mhi_channel(p, 44, 22, &r));
	r.wp = 1;
	assert(!hes_wcn_mhi_channel(p, 44, 20, &r));
	r.wp = 0;
	assert(p[0] == 0xcc);
	assert(hes_wcn_mhi_channel(p, 44, 20, &r) && !memcmp(p, ctx, 44));
	assert(hes_wcn_mhi_channel(p, 44, 21, &r) && p[4] == 2);
	assert(bytes[0] == 0xcc && bytes[45] == 0xcc);

	const uint8_t tre[16] = {
		0x80,0x56,0x34,0x12, 1,0,0,0, 0xcd,0xab,0,0, 0,6,2,0
	};
	assert(hes_wcn_mhi_tre(p, 16, UINT64_C(0x112345680), 0xabcd, HES_MHI_IEOT | HES_MHI_BEI));
	assert(!memcmp(p, tre, 16));
	assert(!hes_wcn_mhi_tre(NULL, 16, r.base, 1, 0));
	assert(!hes_wcn_mhi_tre(p, 15, r.base, 1, 0));
	assert(!hes_wcn_mhi_tre(p, 16, r.base + 1, 1, 0));
	assert(!hes_wcn_mhi_tre(p, 16, 0, 1, 0));
	assert(!hes_wcn_mhi_tre(p, 16, r.base, 0, 0));
	assert(!hes_wcn_mhi_tre(p, 16, r.base, 65536, 0));
	assert(!hes_wcn_mhi_tre(p, 16, UINT64_MAX - 3, 5, 0));
	assert(!hes_wcn_mhi_tre(p, 16, r.base, 1, 2));
	assert(!memcmp(p, tre, 16));
	assert(hes_wcn_mhi_tre(p, 16, r.base, 65535, HES_MHI_CHAIN | HES_MHI_IEOB));
	assert(p[8] == 255 && p[9] == 255 && p[12] == 1 && p[13] == 1);
	assert(hes_wcn_mhi_cmd(p, 16, 21, HES_MHI_START_CH));
	const uint8_t start[16] = { [14] = 0x12, [15] = 21 };
	assert(!memcmp(p, start, 16));
	assert(!hes_wcn_mhi_cmd(p, 16, 256, HES_MHI_STOP_CH));
	assert(!hes_wcn_mhi_cmd(p, 16, 20, 15));
	assert(!hes_wcn_mhi_cmd(p, 15, 20, HES_MHI_RESET_CH));
	assert(!hes_wcn_mhi_cmd(NULL, 16, 20, HES_MHI_RESET_CH));
}

static void
test_boot(void)
{
	struct hes_wcn_bhi im;
	const uint64_t base = UINT64_C(0x198000000);
	const uint64_t top = UINT64_MAX - 4095;
	assert(hes_wcn_bhi_image(base, 0x80000, 0x3fffffff, &im));
	assert(im.addr_high == 1 && im.addr_low == 0x98000000 &&
	       im.size == 0x80000 && im.sequence == 0x3fffffff);
	assert(!hes_wcn_bhi_image(base, 1, 1, NULL));
	assert(!hes_wcn_bhi_image(base + 1, 1, 1, &im));
	assert(!hes_wcn_bhi_image(0, 1, 1, &im));
	assert(!hes_wcn_bhi_image(base, 0, 1, &im));
	assert(!hes_wcn_bhi_image(base, UINT64_C(1) << 32, 1, &im));
	assert(!hes_wcn_bhi_image(top, 4097, 1, &im));
	assert(!hes_wcn_bhi_image(base, 1, 0, &im));
	assert(!hes_wcn_bhi_image(base, 1, 0x40000000, &im));

	uint8_t buf[34], *p = buf + 1;
	memset(buf, 0xa5, sizeof(buf));
	const uint8_t vec[32] = {
		0,0,0,0x98, 1,0,0,0, 0,0,8,0, 0,0,0,0,
		0,0,8,0x98, 1,0,0,0, 3,0,0,0, 0,0,0,0
	};
	assert(!hes_wcn_bhie_vectors(NULL, 32, base, 1));
	assert(!hes_wcn_bhie_vectors(p, 32, base, 0));
	assert(!hes_wcn_bhie_vectors(p, 32, base + 4, 1));
	assert(!hes_wcn_bhie_vectors(p, 31, base, 0x80003));
	assert(!hes_wcn_bhie_vectors(p, 32, top, 4097));
	assert(!hes_wcn_bhie_vectors(p, SIZE_MAX, base, UINT64_C(1) << 50));
	assert(p[0] == 0xa5);
	assert(hes_wcn_bhie_vectors(p, 32, base, 0x80000) == 16);
	assert(!memcmp(p, vec, 16) && p[16] == 0xa5);
	assert(hes_wcn_bhie_vectors(p, 32, base, 0x80003) == 32);
	assert(!memcmp(p, vec, 32) && buf[0] == 0xa5 && buf[33] == 0xa5);
}

static void
test_qrtr(void)
{
	const uint8_t data[20] = { 5, 9, 11 };
	const uint8_t wire[36] = {
		1,0,0,0, 1,0,0,0, 0x78,0x56,0x34,0x12, 2,0,0,0,
		1,0,0,0, 3,0,0,0, 3,0,0,0, 4,0,0,0, 5,9,11,0
	};
	struct hes_wcn_qrtr q = { HES_QRTR_DATA, 0x12345678, 2, 3, 4, true, data, 3 };
	struct hes_wcn_qrtr decoded;
	uint8_t buf[54], *p = buf + 1;
	memset(buf, 0xcc, sizeof(buf));
	assert(!hes_wcn_qrtr_encode(NULL, 36, &q));
	assert(!hes_wcn_qrtr_encode(p, 36, NULL));
	assert(!hes_wcn_qrtr_encode(p, 35, &q) && p[0] == 0xcc);
	assert(hes_wcn_qrtr_encode(p, 36, &q) == 36);
	assert(!memcmp(p, wire, 36) && buf[0] == 0xcc && p[36] == 0xcc);
	assert(hes_wcn_qrtr_decode(p, 36, &decoded));
	assert(decoded.type == 1 && decoded.src_node == q.src_node && decoded.src_port == 2);
	assert(decoded.dst_node == 3 && decoded.dst_port == 4 && decoded.confirm_rx);
	assert(decoded.len == 3 && decoded.payload == p + 32 && !memcmp(decoded.payload, data, 3));
	for (size_t n = 0; n < 36; ++n)
		assert(!hes_wcn_qrtr_decode(p, n, &decoded));
	assert(!hes_wcn_qrtr_decode(NULL, 36, &decoded));
	assert(!hes_wcn_qrtr_decode(p, 36, NULL));
	assert(!hes_wcn_qrtr_decode(p, 40, &decoded));
	const unsigned offsets[] = { 0, 4, 16, 20 };
	for (size_t i = 0; i < COUNT(offsets); ++i) {
		memset(p + offsets[i], 0xff, 4);
		assert(!hes_wcn_qrtr_decode(p, 36, &decoded));
		memcpy(p, wire, sizeof(wire));
	}
	p[20] = 0;
	assert(!hes_wcn_qrtr_decode(p, 32, &decoded));
	assert(decoded.len == 3 && decoded.dst_port == 4);
	q.len = SIZE_MAX;
	assert(!hes_wcn_qrtr_encode(p, SIZE_MAX, &q));
	q.len = 0;
	assert(!hes_wcn_qrtr_encode(p, 36, &q));
	q.len = 20;
	q.payload = NULL;
	assert(!hes_wcn_qrtr_encode(p, 52, &q));
	q.payload = data;
	q.type = HES_QRTR_NEW_SERVER;
	assert(!hes_wcn_qrtr_encode(p, 52, &q));
	q.dst_port = HES_QRTR_CTRL_PORT;
	q.len = 19;
	assert(!hes_wcn_qrtr_encode(p, 52, &q));
	q.len = 20;
	assert(hes_wcn_qrtr_encode(p, 52, &q) == 52);
	assert(hes_wcn_qrtr_decode(p, 52, &decoded) && decoded.dst_port == 0xfffffffe);
	p[20] = 19;
	assert(!hes_wcn_qrtr_decode(p, 52, &decoded));
}

static void
test_h4(void)
{
	static const struct {
		uint8_t wire[8];
		size_t n, header;
		uint16_t field;
	} frames[] = {
		{ { 1, 3, 12, 0 }, 4, 4, 0x0c03 },
		{ { 1, 1, 16, 0 }, 4, 4, 0x1001 },
		{ { 1, 1, 4, 2, 3, 4 }, 6, 4, 0x0401 },
		{ { 2, 0x23, 0x21, 3, 0, 1, 2, 3 }, 8, 5, 0x2123 },
		{ { 3, 0x21, 0x10, 1, 7 }, 5, 4, 0x1021 },
		{ { 4, 0x0e, 4, 1, 3, 12, 0 }, 7, 3, 0x0e }
	};
	uint8_t buf[12], *p = buf + 1;
	struct hes_wcn_h4 h;
	for (size_t i = 0; i < COUNT(frames); ++i) {
		const uint8_t *wire = frames[i].wire;
		size_t n = frames[i].n, header = frames[i].header;
		for (size_t j = 0; j < n; ++j) {
			assert(hes_wcn_h4_size(wire, j) == (j < header ? 0 : n));
			assert(!hes_wcn_h4_decode(wire, j, &h));
		}
		assert(hes_wcn_h4_decode(wire, n, &h) == n);
		assert(h.type == wire[0] && h.field == frames[i].field);
		assert(h.payload == wire + header && h.len == n - header);
		memset(buf, 0xcc, sizeof(buf));
		assert(!hes_wcn_h4_encode(p, n - 1, &h) && p[0] == 0xcc);
		assert(hes_wcn_h4_encode(p, n, &h) == n);
		assert(!memcmp(p, wire, n) && p[n] == 0xcc && buf[0] == 0xcc);
		assert(hes_wcn_h4_decode(p, n + 1, &h) == n); /* next byte belongs to stream */
	}
	assert(hes_wcn_h4_reset(p, 4) == 4 && !memcmp(p, frames[0].wire, 4));
	assert(hes_wcn_h4_read_version(p + 4, 4) == 4 && !memcmp(p + 4, frames[1].wire, 4));
	assert(hes_wcn_h4_decode(p, 8, &h) == 4 && h.field == 0x0c03);
	assert(hes_wcn_h4_decode(p + 4, 4, &h) == 4 && h.field == 0x1001);
	assert(!hes_wcn_h4_reset(p, 3) && !hes_wcn_h4_read_version(NULL, 4));
	assert(!hes_wcn_h4_encode(NULL, 4, &h) && !hes_wcn_h4_encode(p, 4, NULL));
	assert(!hes_wcn_h4_size(NULL, 4) && !hes_wcn_h4_decode(NULL, 4, &h));
	assert(!hes_wcn_h4_decode(p, 4, NULL));
	const uint8_t invalid[][5] = {
		{ 0xfd }, { 0 }, { 1, 0, 0 }, { 2, 1, 0xc0 }, { 2, 0, 0x0f },
		{ 3, 0, 0x40 }, { 4, 0 }
	};
	for (size_t i = 0; i < COUNT(invalid); ++i)
		assert(!hes_wcn_h4_size(invalid[i], 5));
	const uint8_t huge[] = { 2, 1, 0, 0xff, 0xff };
	assert(hes_wcn_h4_size(huge, 5) == 65540);
	assert(!hes_wcn_h4_decode(huge, 5, &h));
	h = (struct hes_wcn_h4){ HES_H4_EVT, 0x100, NULL, 0 };
	assert(!hes_wcn_h4_encode(p, 8, &h));
	h.field = 1;
	h.len = 1;
	assert(!hes_wcn_h4_encode(p, 8, &h));
	h.payload = huge;
	h.len = 256;
	assert(!hes_wcn_h4_encode(p, SIZE_MAX, &h));
	h.type = HES_H4_ACL;
	h.len = SIZE_MAX;
	assert(!hes_wcn_h4_encode(p, SIZE_MAX, &h));

	static uint8_t data[65535], whole[65540];
	data[65534] = 42;
	h.payload = data;
	h.len = sizeof(data);
	assert(hes_wcn_h4_encode(whole, sizeof(whole), &h) == sizeof(whole));
	assert(!memcmp(whole, huge, 5));
	assert(hes_wcn_h4_decode(whole, sizeof(whole), &h) == sizeof(whole));
	assert(h.len == 65535 && h.payload[65534] == 42);
}

#ifdef HES_TEST_DRIVERS
#include "HesWcn7850BtUart.h"
#include "HesWcn7850Pcie.h"

struct fake_wcn_mmio {
	uint32_t core_domain, phy_domain, reset, phy_reset;
	uint32_t ahb, aux, phy_aux, pipe, master, slave, q2a;
	uint32_t phy_status, phy_power_down;
	uint32_t parf_sys, parf_phy, parf_ltssm;
};

static bool fake_pcie_read(void *ctx, uint64_t pa, uint32_t *out)
{
	const struct fake_wcn_mmio *f = ctx;
	switch (pa) {
	case HES_WCN_GCC_PCIE + 0x004: *out = f->core_domain; return true;
	case HES_WCN_GCC_PCIE + 0x1000: *out = f->phy_domain; return true;
	case HES_WCN_GCC_PCIE + 0x000: *out = f->reset; return true;
	case HES_WCN_GCC_PCIE + 0x101c: *out = f->phy_reset; return true;
	case HES_WCN_GCC_PCIE + 0x040: *out = f->ahb; return true;
	case HES_WCN_GCC_PCIE + 0x044: *out = f->aux; return true;
	case HES_WCN_GCC_PCIE + 0x054: *out = f->phy_aux; return true;
	case HES_WCN_GCC_PCIE + 0x064: *out = f->pipe; return true;
	case HES_WCN_GCC_PCIE + 0x030: *out = f->master; return true;
	case HES_WCN_GCC_PCIE + 0x020: *out = f->slave; return true;
	case HES_WCN_GCC_PCIE + 0x01c: *out = f->q2a; return true;
	case HES_WCN_PHY_BASE + HES_WCN_PHY_STATUS: *out = f->phy_status; return true;
	case HES_WCN_PHY_BASE + HES_WCN_PHY_POWER_DOWN: *out = f->phy_power_down; return true;
	case HES_WCN_PARF_BASE + 0x000: *out = f->parf_sys; return true;
	case HES_WCN_PARF_BASE + 0x040: *out = f->parf_phy; return true;
	case HES_WCN_PARF_BASE + 0x1b0: *out = f->parf_ltssm; return true;
	default: return false;
	}
}

static void
test_drivers(void)
{
	struct fake_wcn_mmio f = {
		.core_domain = 1U << 31, .phy_domain = 1U << 31,
		.phy_status = 0U, .phy_power_down = 1U,
		.parf_sys = 0x1234U, .parf_phy = 0x56U, .parf_ltssm = 1U << 8
	};
	const struct hes_wcn_pcie_io pio = { &f, fake_pcie_read, NULL };
	struct hes_wcn_pcie_clocks clks = {0};
	struct hes_wcn_parf parf = {0};
	struct hes_wcn_phy phy = {0};
	assert(hes_wcn_pcie_census_clocks(&pio, &clks));
	assert(clks.parf && clks.phy && clks.link);
	assert(hes_wcn_pcie_census_parf(&pio, &parf) && parf.sys_ctrl == 0x1234U);
	assert(hes_wcn_pcie_census_phy(&pio, &phy) && phy.powered && phy.locked);
	f.phy_status = 1U << HES_WCN_PHY_STATUS_BIT;
	assert(hes_wcn_pcie_census_phy(&pio, &phy) && phy.powered && !phy.locked);
	f.phy_power_down = 0U;
	assert(hes_wcn_pcie_census_phy(&pio, &phy) && !phy.powered && !phy.locked);

	uint8_t wake = 0;
	assert(hes_wcn_bt_wake(&wake, 1) == 1 && wake == HES_WCN_BT_WAKE_BYTE);
	assert(hes_wcn_bt_wake(&wake, 0) == 0);
	const uint8_t ok_evt[7] = { 0x04, 0x0e, 0x04, 0x01, 0x03, 0x0c, 0x00 };
	struct hes_wcn_bt_complete cc = {0};
	assert(hes_wcn_bt_reset_complete(ok_evt, sizeof(ok_evt), &cc));
	assert(cc.ncmd == 1 && cc.status == 0);
	assert(!hes_wcn_bt_reset_complete(ok_evt, 6, &cc));
	struct hes_wcn_bt_stream st = {0};
	const uint8_t noisy[] = { 0xfd, 0xaa, 0x04, 0x0e, 0x04, 0x01, 0x03, 0x0c, 0x00 };
	bool found = false;
	for (size_t i = 0; i < sizeof(noisy); ++i) {
		if (hes_wcn_bt_feed(&st, noisy[i], &cc)) {
			found = (i == sizeof(noisy) - 1 && cc.ncmd == 1 && cc.status == 0);
		}
	}
	assert(found);
}
#endif

int
main(void)
{
	test_pci();
	test_translation();
	test_mhi_ring();
	test_mhi_records();
	test_boot();
	test_qrtr();
	test_h4();
#ifdef HES_TEST_DRIVERS
	test_drivers();
#endif
	puts("HES-W00 WCN7850: PCIe, iATU, MHI, BHI/BHIe, QRTR and H4 passed");
	return 0;
}
