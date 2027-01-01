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
test_qrtr_compact(void)
{
	/* Independent compact-header wire fixture, including opaque extensions,
	 * unknown flag bits, unaligned input and nonzero payload padding. */
	const uint8_t wire[] = {
		3,1,0xa1,4, 3,0,0,0, 7,0,1,0x40, 1,0,0,0x40,
		0x91,0x82,0x73,0x64, 5,9,11,0xff
	};
	uint8_t bytes[320], *p = bytes + 1;
	memcpy(p, wire, sizeof(wire));
	struct hes_wcn_qrtr decoded;
	assert(hes_wcn_qrtr_decode(p, sizeof(wire), &decoded));
	assert(decoded.type == HES_QRTR_DATA && decoded.src_node == 7 &&
	       decoded.src_port == 0x4001 && decoded.dst_node == 1 &&
	       decoded.dst_port == 0x4000 && decoded.confirm_rx && decoded.len == 3 &&
	       decoded.payload == p + 20 && !memcmp(decoded.payload, wire + 20, 3));
	struct hes_wcn_qrtr before = decoded;
	for (size_t n = 0; n < sizeof(wire); ++n) {
		assert(!hes_wcn_qrtr_decode(p, n, &decoded));
		assert(!memcmp(&decoded, &before, sizeof(decoded)));
	}
	const unsigned offsets[] = {0, 1, 3, 4};
	for (size_t i = 0; i < COUNT(offsets); ++i) {
		p[offsets[i]] = 0xff;
		assert(!hes_wcn_qrtr_decode(p, sizeof(wire), &decoded));
		assert(!memcmp(&decoded, &before, sizeof(decoded)));
		memcpy(p, wire, sizeof(wire));
	}
	p[0] = 2; /* The compact format uses wire version 3, not 2. */
	assert(!hes_wcn_qrtr_decode(p, sizeof(wire), &decoded));
	memcpy(p, wire, sizeof(wire));
	memset(p + 4, 0xff, 4);
	assert(!hes_wcn_qrtr_decode(p, sizeof(wire), &decoded));
	/* Every representable extension length: only aligned, complete headers
	 * plus exactly one padded payload are accepted. No extension is parsed. */
	for (unsigned n = 0; n <= 255; ++n) {
		memcpy(p, wire, 16); p[3] = (uint8_t)n;
		memset(p + 16, 0xa5, n); memcpy(p + 16 + n, wire + 20, 4);
		assert(hes_wcn_qrtr_decode(p, 20 + n, &decoded) == !(n & 3U));
		if (!(n & 3U)) {
			assert(decoded.payload == p + 16 + n && decoded.len == 3);
			assert(!memcmp(decoded.payload, wire + 20, 3));
		}
	}
	/* Compact control ports are widened; a legacy destination is accepted
	 * in either format. Source 0xffff remains an ordinary source port. */
	const uint8_t hello[] = {
		3,2,0,0, 20,0,0,0, 7,0,0xfe,0xff, 1,0,0xff,0xff,
		2,0,0,0, 0,0,0,0, 0,0,0,0, 0,0,0,0, 0,0,0,0
	};
	memcpy(p, hello, sizeof(hello));
	assert(hes_wcn_qrtr_decode(p, sizeof(hello), &decoded));
	assert(decoded.src_port == HES_QRTR_CTRL_PORT && decoded.dst_port == HES_QRTR_CTRL_PORT);
	p[14] = 0xfe;
	assert(hes_wcn_qrtr_decode(p, sizeof(hello), &decoded) && decoded.dst_port == HES_QRTR_CTRL_PORT);
	p[10] = 0xff;
	assert(hes_wcn_qrtr_decode(p, sizeof(hello), &decoded) && decoded.src_port == 0xffff);
	uint8_t v1[52];
	decoded.src_port = HES_QRTR_CTRL_PORT;
	assert(hes_wcn_qrtr_encode(v1, sizeof(v1), &decoded) == sizeof(v1));
	v1[28] = 0xff; v1[29] = 0xff; v1[30] = 0; v1[31] = 0;
	assert(hes_wcn_qrtr_decode(v1, sizeof(v1), &decoded) && decoded.dst_port == HES_QRTR_CTRL_PORT);
	puts("WCN QRTR: v1/v2 wire fixtures, 256 extension lengths and control ports passed");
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
#include <errno.h>
#include "HesWcn7850BtFw.h"
#include "HesWcn7850BtUart.h"
#include "HesWcn7850Fw.h"
#include "HesWcn7850Pcie.h"
#include "HesWcn7850Qmi.h"
#include "HesWcn7850StageProto.h"
#include "HesWcn7850Wire.h"

/* Keep earlier driver-only and firmware-only link commands runnable.
 * Report explicitly when an optional group is absent. */
#ifdef __GNUC__
#pragma weak hes_wcn_qmi_tlv_encode
#pragma weak hes_wcn_qmi_tlv_decode
#pragma weak hes_wcn_qmi_decode
#pragma weak hes_wcn_qmi_init
#pragma weak hes_wcn_qmi_request
#pragma weak hes_wcn_qmi_response
#pragma weak hes_wcn_fw_validate
#pragma weak hes_wcn_fw_prepare
#pragma weak hes_wcn_fw_chunk
#pragma weak hes_wcn_fw_init
#pragma weak hes_wcn_fw_transition
#pragma weak hes_wcn_fw_start
#pragma weak hes_wcn_fw_transfer
#pragma weak hes_wcn_fw_event
#pragma weak hes_wcn_fw_wlfw
#pragma weak hes_wcn_bt_tlv_parse
#pragma weak hes_wcn_bt_edl
#pragma weak hes_wcn_bt_baud
#pragma weak hes_wcn_bt_fw_init
#pragma weak hes_wcn_bt_fw_next
#pragma weak hes_wcn_bt_fw_ack
#pragma weak hes_wcn_bt_download
#pragma weak hes_wcn_stage_plan
#pragma weak hes_wcn_stage_blob
#pragma weak hes_wcn_stage_prepare
#pragma weak hes_wcn_apple80211
#pragma weak hes_wcn_uart_divider
#endif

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

/* Eight 4K global pages, eight banks, bank 0 reserved for stage 2.
 * Bank 5 is the last usable one before the two display banks. */
enum { CB = 0xd000, TLBIASID = CB + 0x610, TLBSYNC = CB + 0x7f0, TLBSTATUS = CB + 0x7f4 };
struct fake_smmu {
	uint32_t regs[0x10000 / 4];
	unsigned writes, polls, busy, fail_write;
	bool change_route, bad_readback;
};

static bool smmu_read(void *ctx, uint64_t pa, uint32_t *v)
{
	struct fake_smmu *s = ctx;
	uint64_t off = pa - HES_WCN_SMMU_BASE;
	assert(!(off & 3) && off < sizeof(s->regs));
	*v = s->regs[off / 4];
	if (off == TLBSTATUS && s->regs[TLBSYNC / 4]) {
		*v = s->polls++ < s->busy;
		if (s->change_route)
			s->regs[0xc04 / 4] = 4;
	}
	if (s->bad_readback && off == CB + 0x20)
		*v ^= 1;
	return true;
}

static bool smmu_write(void *ctx, uint64_t pa, uint32_t v)
{
	struct fake_smmu *s = ctx;
	static const uint32_t allowed[] = {
		0x1814, 0x1014, CB + 0x10, CB + 0x30, CB + 0x20, CB + 0x24,
		CB + 0x28, CB + 0x2c, CB + 0x38, CB + 0x3c, TLBIASID, TLBSYNC, CB
	};
	assert(s->writes < COUNT(allowed));
	uint32_t off = allowed[s->writes++];
	assert(pa == HES_WCN_SMMU_BASE + off);
	if (off == CB)
		assert(s->polls > s->busy && (v & 1));
	if (s->writes == s->fail_write)
		return false;
	s->regs[off / 4] = v;
	return true;
}

static void test_smmu(void)
{
	const struct fake_smmu initial = { .regs = {
		[0x20/4] = 0x48000004, [0x24/4] = 0x20010008, [0x28/4] = 0x1020,
		[0x800/4] = 0x80001400, [0x804/4] = 0x80001401, [0x808/4] = 0x80000123,
		[0xc00/4] = 5, [0xc04/4] = 5, [0xc08/4] = 4
	} };
	struct fake_smmu s = initial;
	struct hes_wcn_pcie_io io = { &s, smmu_read, smmu_write };
	const struct hes_wcn_stage1 t = { UINT64_C(0xfffffff000), 5, 255 };
	assert(!hes_wcn_smmu_stage1(NULL, &t) && !hes_wcn_smmu_stage1(&io, NULL));
	io.write = NULL;
	assert(!hes_wcn_smmu_stage1(&io, &t));
	io.write = smmu_write;
	const struct hes_wcn_stage1 bad[] = {
		{0,5,1}, {4097,5,1}, {UINT64_C(1)<<40,5,1}, {4096,5,0}, {4096,5,256},
		{4096,0,1}, {4096,6,1}, {4096,7,1}, {4096,UINT32_MAX,1}
	};
	for (size_t i = 0; i < COUNT(bad); ++i) {
		s.regs[0xc00/4] = s.regs[0xc04/4] = bad[i].bank;
		assert(!hes_wcn_smmu_stage1(&io, bad + i) && !s.writes);
	}
	const struct { uint32_t offset, value; } reject[] = {
		{0,1}, {0,8}, {0x20,0x48000081}, {0x20,0x48000001}, {0x20,0x08000004},
		{0x24,0xa0000008}, {0x24,0x20000009}, {0x24,0x70000008}, {0x28,0x1010},
		{0x800,0}, {0x804,0x80001400}, {0x808,0x80011400}, {0x808,UINT32_MAX},
		{0xc00,0x10005}, {0xc04,4}, {0xc08,5}, {CB,1}, {TLBSTATUS,1}
	};
	for (size_t i = 0; i < COUNT(reject); ++i) {
		s = initial;
		s.regs[reject[i].offset/4] = reject[i].value;
		assert(!hes_wcn_smmu_stage1(&io, &t) && !s.writes);
	}
	s = initial;
	s.busy = 999;
	assert(hes_wcn_smmu_stage1(&io, &t) && s.polls == 1000 && s.writes == 13);
	assert(s.regs[(CB + 0x20)/4] == 0xfffff000 && s.regs[(CB + 0x24)/4] == 0xff00ff);
	assert(s.regs[(CB + 0x38)/4] == 0x0444 && !s.regs[(CB + 0x3c)/4]);
	assert(s.regs[(CB + 0x30)/4] == (28U | (2U << 12) | (1U << 23)));
	assert(s.regs[TLBIASID/4] == t.asid && s.regs[TLBSYNC/4] == 1);
	assert(!hes_wcn_smmu_stage1(&io, &t) && s.writes == 13);
	s = initial;
	s.busy = 1000;
	assert(!hes_wcn_smmu_stage1(&io, &t) && s.polls == 1000 && s.writes == 12);
	s = initial;
	s.change_route = true;
	assert(!hes_wcn_smmu_stage1(&io, &t) && s.writes == 12);
	s = initial;
	s.bad_readback = true;
	assert(!hes_wcn_smmu_stage1(&io, &t) && s.writes == 5);
	for (unsigned i = 1; i <= 13; ++i) {
		s = initial;
		s.fail_write = i;
		assert(!hes_wcn_smmu_stage1(&io, &t) && s.writes == i && !s.regs[CB/4]);
	}
}

struct fake_uart {
	uint8_t tx[4 + UINT8_MAX], rx[3 + UINT8_MAX];
	size_t size, sent, received, pending;
	unsigned commands, rates, sleeps, writes, fail_rate;
	bool wrapper_off, se_off, gate_on_start, stalled, bad_last, reply, nack;
};

static bool uart_read(void *ctx, uint64_t pa, uint32_t *v)
{
	struct fake_uart *u = ctx;
	if (pa >= HES_WCN_GCC_QUP3 && pa <= HES_WCN_GCC_QUP3 + 0x1c) {
		*v = u->wrapper_off ? 1U << 31 : 1;
		return true;
	}
	if (pa == HES_WCN_GCC_SE5) {
		*v = u->se_off ? 1U << 31 : 1;
		return true;
	}
	assert(!u->wrapper_off);
	if (pa == HES_WCN_QUP3_BASE + 4) {
		*v = 1;
		return true;
	}
	assert(!u->se_off);
	switch (pa - HES_WCN_BT_UART_BASE) {
	case 0x40: *v = 1U << 12; break;
	case 0x48: case 0x4c: *v = 0x11; break;
	case 0x68: *v = 0x200; break;
	case 0x260: case 0x284: *v = 0x4380e; break;
	case 0x264: case 0x288: *v = 0xc3e0e; break;
	case 0x268: case 0x28c: *v = 8; break;
	case 0x630: *v = 1U << 27; break;
	case 0x64: case 0x258: case 0x25c: case 0x26c: case 0x280:
	case 0x610: case 0x640: *v = 0; break;
	case 0x800: *v = u->stalled && u->sent; break;
	case 0x804:
		*v = (uint32_t)((u->pending + 3) / 4);
		if (*v == 1)
			*v |= 0x80000000U | ((u->bad_last ? 5U : (uint32_t)u->pending) << 28);
		break;
	case 0x780:
		assert(u->pending && u->pending + u->received <= sizeof(u->rx));
		*v = 0;
		for (unsigned i = 0; i < 4 && u->pending; ++i, --u->pending)
			*v |= (uint32_t)u->rx[u->received++] << (8 * i);
		break;
	default: return false;
	}
	return true;
}

static bool uart_write(void *ctx, uint64_t pa, uint32_t v)
{
	struct fake_uart *u = ctx;
	assert(!u->wrapper_off && !u->se_off);
	++u->writes;
	switch (pa - HES_WCN_BT_UART_BASE) {
	case 0x270:
		assert(v && v <= sizeof(u->tx) && u->sent == u->size);
		u->size = v;
		u->sent = 0;
		return true;
	case 0x600:
		assert(v == (1U << 27) && u->size);
		u->se_off = u->gate_on_start;
		return true;
	case 0x700:
		assert(u->sent < u->size);
		for (unsigned i = 0; i < 4 && u->sent < u->size; ++i, v >>= 8)
			u->tx[u->sent++] = (uint8_t)v;
		assert(!v); /* zero-fill the final word */
		if (u->sent == u->size && u->reply) {
			const uint16_t expected[] = { 0xfc48, 0xfc00, 0xfc00, 0x0c03, 0x1001 };
			assert(u->commands < COUNT(expected) && !u->pending);
			assert(get16(u->tx + 1) == expected[u->commands]);
			assert(u->rates == (u->commands ? 2U : 1U));
			uint8_t ack[15] = { 4, 0x0e, 4, 1, u->tx[1], u->tx[2], u->nack };
			if (++u->commands == COUNT(expected))
				ack[2] = 12;
			u->pending = 3 + ack[2];
			u->received = 0;
			memcpy(u->rx, ack, u->pending);
		}
		return true;
	default: return false;
	}
}

static void uart_sleep(void *ctx, unsigned ms)
{
	struct fake_uart *u = ctx;
	u->sleeps += ms;
}

static bool uart_rate(const struct hes_wcn_bt_io *io, uint32_t baud)
{
	struct fake_uart *u = io->ctx;
	assert(baud == (u->rates ? 3000000U : 115200U));
	return ++u->rates != u->fail_rate;
}

static void test_uart(void)
{
	struct fake_uart u = {0};
	struct hes_wcn_bt_io io = { &u, uart_read, uart_write, uart_sleep };
	uint8_t cmd[259] = {1, 0, 0xfc, 255}, event[258] = {4, 0xff, 255}, out[258];
	memset(cmd + 4, 0xff, 255);
	memset(event + 3, 0xff, 255);
	assert(!hes_wcn_bt_uart_send(NULL, cmd, 4) && !hes_wcn_bt_uart_send(&io, NULL, 4));
	assert(!hes_wcn_bt_uart_send(&io, cmd, SIZE_MAX));
	assert(!hes_wcn_bt_uart_send(&io, event, sizeof(event)));
	for (size_t n = 0; n < sizeof(cmd); ++n)
		assert(!hes_wcn_bt_uart_send(&io, cmd, n));
	assert(!u.writes && hes_wcn_bt_uart_send(&io, cmd, sizeof(cmd)));
	assert(u.sent == sizeof(cmd) && !memcmp(u.tx, cmd, sizeof(cmd)));
	assert(!hes_wcn_bt_uart_event(NULL, out, sizeof(out)));
	assert(!hes_wcn_bt_uart_event(&io, NULL, sizeof(out)));
	assert(!hes_wcn_bt_uart_event(&io, out, 2));
	for (size_t n = 3; n <= sizeof(event); ++n) {
		u = (struct fake_uart){ .pending = n };
		event[2] = (uint8_t)(n - 3);
		memcpy(u.rx, event, n);
		assert(hes_wcn_bt_uart_event(&io, out, n) == n && !memcmp(out, event, n));
	}
	for (unsigned i = 0; i < 5; ++i) {
		u = (struct fake_uart){ .pending = 7, .rx = {4, 0x0e, 4, 1, 3, 12, 0} };
		if (i == 0) u.bad_last = true;
		if (i == 1) u.rx[0] = 1;
		if (i == 2) u.pending = 6;
		if (i == 3) u.pending = 8;
		out[0] = 0xcc;
		assert(!hes_wcn_bt_uart_event(&io, out, i == 4 ? 6 : sizeof(out)) && out[0] == 0xcc);
		if (i == 2) assert(u.sleeps == 98); /* two FIFO reads, then timeout */
	}
	u = (struct fake_uart){ .wrapper_off = true };
	assert(!hes_wcn_bt_uart_send(&io, cmd, sizeof(cmd)) && !u.writes);
	assert(!hes_wcn_bt_uart_event(&io, out, sizeof(out)) && !u.sleeps);
	u = (struct fake_uart){ .gate_on_start = true };
	assert(!hes_wcn_bt_uart_send(&io, cmd, sizeof(cmd)) && u.writes == 2 && !u.sent);
	u = (struct fake_uart){ .stalled = true };
	assert(!hes_wcn_bt_uart_send(&io, cmd, sizeof(cmd)) && u.sleeps == 20);
}

static void patch_image(uint8_t *file, size_t n)
{
	assert(n >= 29);
	put32(file, HES_BT_PATCH | (uint32_t)(n - 4) << 8);
	put32(file + 4, (uint32_t)n - 4);
	put32(file + 8, (uint32_t)n - 28);
	for (size_t i = 28; i < n; ++i)
		file[i] = (uint8_t)i;
}

static void test_stage_plan(void)
{
	struct hes_wcn_reservation r = {
		.ncb = 128, .rc_sid = HES_WCN_RC_SID, .ep_sid = HES_WCN_EP_SID,
		.context = { UINT64_C(0xfffffff000), 0, 255 }
	};
	struct hes_wcn_stage1 plan = {0};
	assert(!hes_wcn_stage_plan(NULL, &plan) && !hes_wcn_stage_plan(&r, NULL));
	for (unsigned i = 0; i < 128; ++i) {
		r.context.bank = i;
		assert(hes_wcn_stage_plan(&r, &plan) == (i < 126));
		if (i < 126)
			assert(plan.bank == i && plan.asid == 255 && plan.ttbr0 == r.context.ttbr0);
		r.shared[i / 64] = UINT64_C(1) << (i % 64);
		assert(!hes_wcn_stage_plan(&r, &plan));
		r.reserved[i / 64] = r.shared[i / 64];
		r.shared[i / 64] = 0;
		assert(!hes_wcn_stage_plan(&r, &plan));
		r.reserved[i / 64] = 0;
	}
	assert(plan.bank == 125);
	r.ncb = 3;
	r.context.bank = 0;
	assert(hes_wcn_stage_plan(&r, &plan));
	for (unsigned asid = 1; asid <= 255; ++asid) {
		r.context.asid = asid;
		assert(hes_wcn_stage_plan(&r, &plan));
		r.used_asids[asid / 64] = UINT64_C(1) << (asid % 64);
		assert(!hes_wcn_stage_plan(&r, &plan));
		r.used_asids[asid / 64] = 0;
	}
	const uint32_t bad_counts[] = {0, 1, 2, 129, UINT32_MAX};
	for (size_t i = 0; i < COUNT(bad_counts); ++i) {
		r.ncb = bad_counts[i];
		assert(!hes_wcn_stage_plan(&r, &plan));
	}
	r.ncb = 8;
	const struct hes_wcn_stage1 bad[] = {
		{4096, 6, 1}, {4096, 7, 1}, {4096, 8, 1}, {4096, UINT32_MAX, 1},
		{4096, 5, 0}, {4096, 5, 256}, {0, 5, 1}, {4097, 5, 1}, {UINT64_C(1) << 40, 5, 1}
	};
	for (size_t i = 0; i < COUNT(bad); ++i) {
		r.context = bad[i];
		assert(!hes_wcn_stage_plan(&r, &plan));
	}
	r.context = (struct hes_wcn_stage1){4096, 5, 1};
	const uint32_t sid[][2] = {
		{0x1401, 0x1400}, {0x1400, 0x1400}, {0x1401, 0x1401}, {0x1400, 0x1402},
		{0x9400, 0x1401}, {0x1400, 0x9401}, {0x1001400, 0x1401}, {0x1400, UINT32_MAX}
	};
	for (size_t i = 0; i < COUNT(sid); ++i) {
		r.rc_sid = sid[i][0];
		r.ep_sid = sid[i][1];
		assert(!hes_wcn_stage_plan(&r, &plan));
	}
	assert(plan.bank == 0 && plan.asid == 255);
}

static void test_stage_blobs(void)
{
	_Alignas(4096) static uint8_t pages[3][4096];
	uint8_t *elf = pages[0], patch[30] = {0}, board[2] = {0};
	const uint64_t base = HES_WCN_IOVA_BASE + HES_WCN_POOL_ALIGN;
	const struct hes_wcn_fw_layout layout = {
		{elf, 85, base}, {pages[1], 7, base + 4096}, pages[2], 4096, base + 8192, 1
	};
	/* Synthetic ELF32 with one 1-byte load segment after the program header. */
	memcpy(elf, "\177ELF\1\1\1", 7);
	put32(elf + 20, 1);
	put32(elf + 28, 52);
	put16(elf + 40, 52);
	put16(elf + 42, 32);
	put16(elf + 44, 1);
	put32(elf + 52, 1);
	put32(elf + 56, 84);
	put32(elf + 68, 1);
	put32(elf + 72, 1);
	patch_image(patch + 1, 29);
	const struct { enum hes_wcn_blob_kind kind; const uint8_t *data; size_t len, cap; } blobs[] = {
		{HES_WCN_AMSS, elf, 85, HES_WCN_POOL_SIZE}, {HES_WCN_M3, pages[1], 7, HES_WCN_M3_MAX},
		{HES_WCN_BDF, board + 1, 1, HES_WCN_BDF_MAX}, {HES_WCN_BT_PATCH, patch + 1, 29, HES_WCN_BT_MAX}
	};
	for (size_t i = 0; i < COUNT(blobs); ++i) {
		enum hes_wcn_blob_kind kind = blobs[i].kind;
		const uint8_t *p = blobs[i].data;
		assert(hes_wcn_stage_blob(kind, p, blobs[i].len));
		assert(!hes_wcn_stage_blob(kind, NULL, blobs[i].len));
		assert(!hes_wcn_stage_blob(kind, p, 0));
		assert(!hes_wcn_stage_blob(kind, p, blobs[i].cap + 1));
		assert(!hes_wcn_stage_blob(kind, p, SIZE_MAX));
	}
	assert(!hes_wcn_stage_blob(99, elf, 85));
	assert(!hes_wcn_stage_blob(HES_WCN_AMSS, elf, 84));
	assert(!hes_wcn_stage_blob(HES_WCN_BT_PATCH, patch + 1, 28));
	uint8_t nvm[17] = {HES_BT_NVM, 13, 0, 0, 1, 0, 1};
	assert(!hes_wcn_stage_blob(HES_WCN_BT_PATCH, nvm, sizeof(nvm)));

	struct hes_wcn_fw_plan plan;
	assert(hes_wcn_stage_prepare(&layout, board, 2, &plan));
	assert(plan.chunks == 1 && get64(pages[2]) == base && get64(pages[2] + 8) == 85);
	assert(!hes_wcn_stage_prepare(NULL, board, 2, &plan));
	assert(!hes_wcn_stage_prepare(&layout, board, 2, NULL));
	assert(!hes_wcn_stage_prepare(&layout, NULL, 2, &plan));
	assert(!hes_wcn_stage_prepare(&layout, board, 0, &plan));
	assert(!hes_wcn_stage_prepare(&layout, pages[2], 1, &plan));
	pages[2][0] = 0xcc;
	for (unsigned i = 0; i < 20; ++i) {
		struct hes_wcn_fw_layout bad = layout;
		switch (i) {
		case 0: ++bad.amss.data; break;
		case 1: ++bad.m3.data; break;
		case 2: ++bad.vectors; break;
		case 3: ++bad.amss.dma; break;
		case 4: ++bad.m3.dma; break;
		case 5: ++bad.vector_dma; break;
		case 6: bad.amss.dma = HES_WCN_IOVA_BASE; break;
		case 7: bad.m3.dma = HES_WCN_IPA_IOVA; break;
		case 8: bad.m3.dma = base; break;
		case 9: bad.vector_dma = bad.m3.dma; break;
		case 10: bad.m3.data = elf; break;
		case 11: bad.vectors = pages[1]; break;
		case 12: bad.amss.data = NULL; break;
		case 13: bad.m3.data = NULL; break;
		case 14: bad.vectors = NULL; break;
		case 15: bad.amss.size = SIZE_MAX; break;
		case 16: bad.m3.size = 0; break;
		case 17: bad.vector_cap = 15; break;
		case 18: bad.vector_cap = SIZE_MAX; break;
		case 19: bad.sequence = 0; break;
		}
		assert(!hes_wcn_stage_prepare(&bad, board, 2, &plan) && pages[2][0] == 0xcc);
	}
}

static void test_stage_ioctl(void)
{
	const unsigned long get = 0xc02869c9UL, set = 0x802869c8UL;
	uint8_t storage[41] = {0}, *req = storage + 1;
	const uint8_t mac[6] = {2, 0, 0, 0, 0, 1}, zero[40] = {0};
	struct hes_wcn_ioctl_reply reply;
	put64(req + 32, UINT64_MAX); /* formatter must never follow this */
	const struct { uint32_t selector, value, bytes; } scalar[] = {
		{13, 0, 8}, {19, 0, 24}, {21, 0xffff, 8}, {50, 1, 8}
	};
	for (size_t i = 0; i < COUNT(scalar); ++i) {
		put32(req + 16, scalar[i].selector);
		for (unsigned n = 0; n <= scalar[i].bytes + 1; ++n) {
			put32(req + 24, n);
			int err = hes_wcn_apple80211(get, req, 40, n, NULL, &reply);
			if (n && n != 4 && n < scalar[i].bytes) {
				assert(err == EINVAL);
				continue;
			}
			assert(!err && reply.value == scalar[i].value);
			assert(reply.length == (n < 5 ? n : scalar[i].bytes));
			if (n == 4)
				assert(get32(reply.data) == reply.value);
			if (n >= 8) {
				assert(get32(reply.data) == 1);
				assert(get32(reply.data + 4) == (scalar[i].selector == 19 ? 1 : reply.value));
				assert(!memcmp(reply.data + 8, zero, sizeof(reply.data) - 8));
			}
		}
	}
	put32(req + 16, HES_WCN_IOC_MAC);
	put32(req + 24, 6);
	assert(!hes_wcn_apple80211(get, req, 40, 6, mac, &reply));
	assert(reply.length == 6 && !memcmp(reply.data, mac, 6));
	assert(hes_wcn_apple80211(get, req, 40, 6, NULL, &reply) == ENETDOWN);
	assert(hes_wcn_apple80211(get, req, 40, 6, zero, &reply) == ENETDOWN);
	assert(hes_wcn_apple80211(get, req, 40, 6, (uint8_t[6]){1}, &reply) == ENETDOWN);
	put32(req + 24, 12);
	assert(!hes_wcn_apple80211(get, req, 40, 12, mac, &reply));
	assert(reply.length == 12 && get32(reply.data) == 1 && !memcmp(reply.data + 4, mac, 6));
	assert(!get16(reply.data + 10));
	put32(req + 16, 9);
	assert(!hes_wcn_apple80211(get, req, 40, 12, mac, &reply));
	assert(reply.length == 12 && !memcmp(reply.data + 4, zero, 8));
	put32(req + 16, 1);
	put32(req + 24, HES_WCN_DATA_MAX);
	assert(!hes_wcn_apple80211(get, req, 40, HES_WCN_DATA_MAX, mac, &reply));
	assert(reply.length == 40 && get32(reply.data) == 1 && !memcmp(reply.data + 4, zero, 36));

	struct hes_wcn_ioctl_reply saved = reply;
	for (size_t n = 0; n < 40; ++n)
		assert(hes_wcn_apple80211(get, req, n, HES_WCN_DATA_MAX, mac, &reply) == EINVAL);
	assert(hes_wcn_apple80211(get, NULL, 40, 0, mac, &reply) == EINVAL);
	assert(hes_wcn_apple80211(get, req, 40, 0, mac, NULL) == EINVAL);
	assert(hes_wcn_apple80211(get, req, 41, 0, mac, &reply) == EINVAL);
	assert(hes_wcn_apple80211(get, req, 40, SIZE_MAX, mac, &reply) == EINVAL);
	assert(hes_wcn_apple80211(get, req, 40, 39, mac, &reply) == EINVAL);
	put32(req + 24, UINT32_MAX);
	assert(hes_wcn_apple80211(set, req, 40, HES_WCN_DATA_MAX, mac, &reply) == EINVAL);
	put32(req + 24, 39);
	assert(hes_wcn_apple80211(get, req, 40, 40, mac, &reply) == EINVAL);
	put32(req + 16, 19);
	put32(req + 24, 5);
	assert(hes_wcn_apple80211(set, req, 40, 5, mac, &reply) == EINVAL);
	put32(req + 24, 24);
	assert(hes_wcn_apple80211(set, req, 40, 24, mac, &reply) == EOPNOTSUPP);
	put32(req + 16, 10);
	assert(hes_wcn_apple80211(set, req, 40, 24, mac, &reply) == ENETDOWN);
	put32(req + 16, 20);
	assert(hes_wcn_apple80211(set, req, 40, 24, mac, &reply) == ENETDOWN);
	put32(req + 24, 0);
	assert(hes_wcn_apple80211(set, req, 40, 0, mac, &reply) == EINVAL);
	put32(req + 16, UINT32_MAX);
	assert(hes_wcn_apple80211(get, req, 40, 0, mac, &reply) == EOPNOTSUPP);
	assert(hes_wcn_apple80211(set, req, 40, 0, mac, &reply) == EOPNOTSUPP);
	assert(hes_wcn_apple80211(0, req, 40, 0, mac, &reply) == EOPNOTSUPP);
	assert(!memcmp(&reply, &saved, sizeof(saved)) && get64(req + 32) == UINT64_MAX);
}

static void test_uart_divider(void)
{
	uint32_t cfg;
	assert(hes_wcn_uart_divider(1843200, 115200, &cfg) && cfg == 0x11);
	assert(hes_wcn_uart_divider(7372800, 115200, &cfg) && cfg == 0x41);
	assert(hes_wcn_uart_divider(48000000, 115200, &cfg) && cfg == 0x1a1);
	assert(hes_wcn_uart_divider(48000000, 3000000, &cfg) && cfg == 0x11);
	assert(hes_wcn_uart_divider(96000000, 3000000, &cfg) && cfg == 0x21);
	assert(hes_wcn_uart_divider(47040000, 3000000, &cfg) && cfg == 0x11);
	assert(hes_wcn_uart_divider(48960000, 3000000, &cfg) && cfg == 0x11);
	assert(hes_wcn_uart_divider(UINT64_C(1843200) * 4095, 115200, &cfg) && cfg == 0xfff1);
	assert(!hes_wcn_uart_divider(48000000, 3000000, NULL));
	assert(!hes_wcn_uart_divider(0, 115200, &cfg));
	assert(!hes_wcn_uart_divider(1, 3000000, &cfg));
	assert(!hes_wcn_uart_divider(48000000, 0, &cfg));
	assert(!hes_wcn_uart_divider(48000000, 9600, &cfg));
	assert(!hes_wcn_uart_divider(19200000, 115200, &cfg));
	assert(!hes_wcn_uart_divider(47039999, 3000000, &cfg));
	assert(!hes_wcn_uart_divider(48960001, 3000000, &cfg));
	assert(!hes_wcn_uart_divider(UINT64_C(1843200) * 4096, 115200, &cfg));
	assert(!hes_wcn_uart_divider(UINT64_MAX, 3000000, &cfg) && cfg == 0xfff1);
}

static void test_bt_tlv(void)
{
	uint8_t file[2 * HES_BT_EDL_BYTES + 1] = {0}, cmd[6 + HES_BT_EDL_BYTES];
	struct hes_wcn_bt_tlv image;
	struct hes_wcn_bt_segment seg;
	struct hes_wcn_h4 frame;
	const size_t sizes[] = {29, 242, 243, 244, 486, 487};
	for (size_t i = 0; i < COUNT(sizes); ++i) {
		size_t size = sizes[i];
		patch_image(file, size);
		assert(hes_wcn_bt_tlv_parse(file, size, &image));
		assert(image.file == file && image.type == HES_BT_PATCH && image.size == size);
		assert(image.payload_size == size - 4 && image.segments == (size + 242) / 243);
		size_t at = 0;
		for (size_t j = 0; j < image.segments; ++j) {
			size_t n = size - at > 243 ? 243 : size - at;
			assert(!hes_wcn_bt_edl(cmd, n + 5, &image, j, &seg));
			assert(hes_wcn_bt_edl(cmd, n + 6, &image, j, &seg) == n + 6);
			assert(seg.index == j && seg.count == image.segments && seg.bytes == n);
			assert(seg.remaining == image.segments - j - 1);
			assert(hes_wcn_h4_decode(cmd, n + 6, &frame) == n + 6);
			assert(frame.type == HES_H4_CMD && frame.field == 0xfc00 && frame.len == n + 2);
			assert(frame.payload[0] == 0x1e && frame.payload[1] == n);
			assert(!memcmp(frame.payload + 2, file + at, n));
			at += n;
		}
		assert(at == size && !hes_wcn_bt_edl(cmd, sizeof(cmd), &image, image.segments, &seg));
	}
	assert(!hes_wcn_bt_edl(cmd, sizeof(cmd), &image, SIZE_MAX, &seg));
	assert(!hes_wcn_bt_edl(cmd, sizeof(cmd), &image, 0, NULL));
	assert(!hes_wcn_bt_edl(NULL, sizeof(cmd), &image, 0, &seg));
	assert(!hes_wcn_bt_edl(cmd, sizeof(cmd), NULL, 0, &seg));
	++image.segments;
	assert(!hes_wcn_bt_edl(cmd, sizeof(cmd), &image, 0, &seg));
	for (size_t n = 0; n < sizeof(file); ++n)
		assert(!hes_wcn_bt_tlv_parse(file, n, &image));
	assert(!hes_wcn_bt_tlv_parse(file, SIZE_MAX, &image));
	assert(!hes_wcn_bt_tlv_parse(NULL, sizeof(file), &image));
	assert(!hes_wcn_bt_tlv_parse(file, sizeof(file), NULL));
	put32(file + 8, 0);
	assert(!hes_wcn_bt_tlv_parse(file, sizeof(file), &image));
	put32(file + 8, UINT32_MAX);
	assert(!hes_wcn_bt_tlv_parse(file, sizeof(file), &image));
	put32(file + 8, 2);
	put32(file + 4, 1);
	assert(!hes_wcn_bt_tlv_parse(file, sizeof(file), &image));
	put32(file + 4, UINT32_MAX);
	assert(!hes_wcn_bt_tlv_parse(file, sizeof(file), &image));
	uint8_t nvm[31] = { 2, 27, 0, 0, 1, 0, 1, [16] = 42, 2, 0, 2 };
	assert(hes_wcn_bt_tlv_parse(nvm, sizeof(nvm), &image) && image.type == HES_BT_NVM);
	nvm[19] = 0;
	assert(!hes_wcn_bt_tlv_parse(nvm, sizeof(nvm), &image));
	nvm[19] = 3;
	assert(!hes_wcn_bt_tlv_parse(nvm, sizeof(nvm), &image));
	nvm[19] = 1; /* trailing partial tag */
	assert(!hes_wcn_bt_tlv_parse(nvm, sizeof(nvm), &image));
	nvm[0] = 3;
	assert(!hes_wcn_bt_tlv_parse(nvm, sizeof(nvm), &image));
}

static void test_bt_fw(void)
{
	uint8_t file[244] = {0}, cmd[249];
	patch_image(file, sizeof(file));
	const uint8_t baud[] = {1, 0x48, 0xfc, 1, 0x0e};
	assert(!hes_wcn_bt_baud(cmd, 4, 115200, 3000000));
	assert(!hes_wcn_bt_baud(cmd, 5, 3000000, 115200));
	assert(!hes_wcn_bt_baud(cmd, 5, 115200, UINT32_MAX));
	assert(hes_wcn_bt_baud(cmd, 5, 115200, 3000000) == 5 && !memcmp(cmd, baud, 5));
	struct hes_wcn_bt_fw fw;
	assert(!hes_wcn_bt_fw_init(NULL, file, sizeof(file)));
	assert(!hes_wcn_bt_fw_init(&fw, file, sizeof(file) - 1));
	assert(hes_wcn_bt_fw_init(&fw, file, sizeof(file)));
	const struct {
		enum hes_wcn_bt_phase phase;
		size_t command, len;
		uint8_t ack[15];
	} steps[] = {
		{HES_BT_BAUD, 5, 5, {4, 0xff, 2, 0x92, 1}},
		{HES_BT_EDL, 249, 6, {4, 0xff, 3, 0, 4, 0}},
		{HES_BT_EDL, 7, 8, {4, 0x0e, 5, 1, 0, 0xfc, 0, 0x1e}},
		{HES_BT_RESET, 4, 7, {4, 0x0e, 4, 1, 3, 12, 0}},
		{HES_BT_VERSION, 4, 15, {4, 0x0e, 12, 1, 1, 16, 0}}
	};
	for (size_t i = 0; i < COUNT(steps); ++i) {
		const uint8_t *ack = steps[i].ack;
		size_t n = steps[i].command, len = steps[i].len, next = fw.next;
		assert(fw.phase == steps[i].phase && !fw.waiting);
		assert(!hes_wcn_bt_fw_ack(&fw, ack, len));
		assert(!hes_wcn_bt_fw_next(&fw, NULL, n));
		assert(!hes_wcn_bt_fw_next(&fw, cmd, n - 1) && !fw.waiting);
		assert(hes_wcn_bt_fw_next(&fw, cmd, n) == n && fw.waiting);
		assert(!hes_wcn_bt_fw_next(&fw, cmd, n));
		assert(!hes_wcn_bt_fw_ack(&fw, NULL, len));
		for (size_t j = 0; j < len; ++j)
			assert(!hes_wcn_bt_fw_ack(&fw, ack, j));
		uint8_t bad[16];
		memcpy(bad, ack, len);
		bad[ack[1] == 0xff ? 4 : 6] ^= 1;
		assert(!hes_wcn_bt_fw_ack(&fw, bad, len));
		assert(!hes_wcn_bt_fw_ack(&fw, ack, len + 1));
		assert(fw.waiting && fw.next == next && fw.phase == steps[i].phase);
		assert(hes_wcn_bt_fw_ack(&fw, ack, len) && !fw.waiting);
	}
	assert(fw.phase == HES_BT_DONE && fw.next == 2 && !hes_wcn_bt_fw_next(&fw, cmd, sizeof(cmd)));
	struct fake_uart u = { .reply = true };
	struct hes_wcn_bt_io io = { &u, uart_read, uart_write, uart_sleep };
	assert(!hes_wcn_bt_download(&fw, &io, uart_rate));
	assert(hes_wcn_bt_fw_init(&fw, file, sizeof(file)));
	assert(!hes_wcn_bt_download(&fw, NULL, uart_rate));
	assert(!hes_wcn_bt_download(&fw, &io, NULL));
	assert(hes_wcn_bt_download(&fw, &io, uart_rate));
	assert(fw.phase == HES_BT_DONE && u.commands == 5 && u.rates == 2);
	assert(hes_wcn_bt_fw_init(&fw, file, sizeof(file)));
	u = (struct fake_uart){ .se_off = true };
	assert(!hes_wcn_bt_download(&fw, &io, uart_rate) && !u.rates && !u.writes);
	u = (struct fake_uart){ .fail_rate = 1 };
	assert(!hes_wcn_bt_download(&fw, &io, uart_rate) && !u.writes);
	u = (struct fake_uart){ .reply = true, .fail_rate = 2 };
	assert(!hes_wcn_bt_download(&fw, &io, uart_rate) && u.commands == 1 && !u.received);
	assert(hes_wcn_bt_fw_init(&fw, file, sizeof(file)));
	u = (struct fake_uart){ .reply = true, .nack = true };
	assert(!hes_wcn_bt_download(&fw, &io, uart_rate) && u.commands == 1 && !fw.next);
	assert(hes_wcn_bt_fw_init(&fw, file, sizeof(file)));
	u = (struct fake_uart){0};
	assert(!hes_wcn_bt_download(&fw, &io, uart_rate) && u.sleeps == 100);
}

static void test_qmi_tlv(void)
{
	static uint8_t value[UINT16_MAX - 3], buf[UINT16_MAX + 2];
	uint8_t *p = buf + 1;
	struct hes_wcn_qmi_tlv f = { 0xff, value, sizeof(value) }, view;
	memset(buf, 0xcc, sizeof(buf));
	value[sizeof(value) - 1] = 0xa5;
	assert(!hes_wcn_qmi_tlv_encode(NULL, UINT16_MAX, &f));
	assert(!hes_wcn_qmi_tlv_encode(p, UINT16_MAX, NULL));
	assert(!hes_wcn_qmi_tlv_encode(p, UINT16_MAX - 1, &f) && *p == 0xcc);
	assert(hes_wcn_qmi_tlv_encode(p, UINT16_MAX, &f) == UINT16_MAX);
	assert(p[0] == 0xff && p[1] == 0xfc && p[2] == 0xff && p[UINT16_MAX - 1] == 0xa5);
	assert(buf[0] == 0xcc && p[UINT16_MAX] == 0xcc);
	assert(hes_wcn_qmi_tlv_decode(p, UINT16_MAX, &view) == UINT16_MAX);
	assert(view.value == p + 3 && view.tag == f.tag && view.len == f.len);
	assert(!memcmp(view.value, f.value, f.len));
	assert(!hes_wcn_qmi_tlv_decode(NULL, UINT16_MAX, &view));
	assert(!hes_wcn_qmi_tlv_decode(p, UINT16_MAX, NULL));
	assert(!hes_wcn_qmi_tlv_decode(p, SIZE_MAX, &view));
	for (size_t i = 0; i < UINT16_MAX; ++i)
		assert(!hes_wcn_qmi_tlv_decode(p, i, &view));
	const size_t invalid[] = {0, UINT16_MAX - 2, SIZE_MAX};
	for (size_t i = 0; i < COUNT(invalid); ++i) {
		f.len = invalid[i];
		assert(!hes_wcn_qmi_tlv_encode(p, SIZE_MAX, &f));
	}
	f.len = 1;
	f.tag = 0;
	assert(!hes_wcn_qmi_tlv_encode(p, 4, &f));
	f.tag = 1;
	f.value = NULL;
	assert(!hes_wcn_qmi_tlv_encode(p, 4, &f));
	put16(p + 1, 0);
	assert(!hes_wcn_qmi_tlv_decode(p, 4, &view));
	p[0] = 0;
	put16(p + 1, 1);
	assert(!hes_wcn_qmi_tlv_decode(p, 4, &view));
}

static uint8_t bdf[HES_WLFW_BDF_BYTES + 1] = { 0x55, [HES_WLFW_BDF_BYTES] = 0xab };
static const struct hes_wcn_qmi_config client = {
	1, 123, 2, bdf, sizeof(bdf), 0x12345678, 0x99000000, 4096
};
static const uint8_t server[52] = {
	1,0,0,0, 4,0,0,0, 7,0,0,0, 0xfe,0xff,0xff,0xff,
	0,0,0,0, 20,0,0,0, 1,0,0,0, 0xfe,0xff,0xff,0xff,
	4,0,0,0, 0x45,0,0,0, 1,2,0,0, 7,0,0,0, 99,0,0,0
};
static const uint16_t handshake[] = {
	HES_WLFW_IND_REGISTER, HES_WLFW_CAP, HES_WLFW_BDF_DOWNLOAD, HES_WLFW_BDF_DOWNLOAD,
	HES_WLFW_M3_INFO, HES_WLFW_WLAN_CFG, HES_WLFW_WLAN_MODE
};

static size_t qmi_reply(uint8_t *rx, size_t cap, uint16_t txn, uint16_t id, bool fail)
{
	uint8_t payload[21] = {
		2, 0,0, 0,0, 7,0, 2,4,0, 0,0,0,0, 0x11,4,0, 0x78,0x56,0x34,0x12
	};
	put16(payload + 1, txn);
	put16(payload + 3, id);
	if (fail) {
		payload[10] = 1;
		payload[12] = 42;
	}
	if (id == HES_WLFW_CAP)
		payload[5] = 14;
	struct hes_wcn_qrtr reply = {
		HES_QRTR_DATA, 7, 99, 1, 123, false, payload, HES_QMI_HEADER_BYTES + payload[5]
	};
	return hes_wcn_qrtr_encode(rx, cap, &reply);
}

static void test_qmi(void)
{
	struct hes_wcn_qmi q;
	struct hes_wcn_qmi_msg m;
	uint8_t tx[6224], rx[64];
	assert(!hes_wcn_qmi_init(NULL, &client, server, sizeof(server), 1));
	assert(!hes_wcn_qmi_init(&q, NULL, server, sizeof(server), 1));
	assert(!hes_wcn_qmi_init(&q, &client, NULL, sizeof(server), 1));
	assert(!hes_wcn_qmi_init(&q, &client, server, sizeof(server), 0));
	for (size_t n = 0; n < sizeof(server); ++n)
		assert(!hes_wcn_qmi_init(&q, &client, server, n, 1));
	const size_t corrupt[] = {4, 12, 32, 36, 40, 41, 44, 48};
	for (size_t i = 0; i < COUNT(corrupt); ++i) {
		memcpy(rx, server, sizeof(server));
		rx[corrupt[i]] = 0;
		assert(!hes_wcn_qmi_init(&q, &client, rx, sizeof(server), 1));
	}
	struct hes_wcn_qmi_config bad = client;
	bad.port = HES_QRTR_CTRL_PORT;
	assert(!hes_wcn_qmi_init(&q, &bad, server, sizeof(server), 1));
	bad = client;
	bad.instance |= 1U << 24;
	assert(!hes_wcn_qmi_init(&q, &bad, server, sizeof(server), 1));
	bad = client;
	bad.bdf = NULL;
	assert(!hes_wcn_qmi_init(&q, &bad, server, sizeof(server), 1));
	bad = client;
	bad.bdf_size = 0;
	assert(!hes_wcn_qmi_init(&q, &bad, server, sizeof(server), 1));
#if SIZE_MAX > UINT32_MAX
	bad.bdf_size = SIZE_MAX;
	assert(!hes_wcn_qmi_init(&q, &bad, server, sizeof(server), 1));
#endif
	bad = client;
	bad.m3_dma++;
	assert(!hes_wcn_qmi_init(&q, &bad, server, sizeof(server), 1));
	bad.m3_dma = HES_WCN_IPA_IOVA - 4096;
	bad.m3_size = 4097;
	assert(!hes_wcn_qmi_init(&q, &bad, server, sizeof(server), 1));
	assert(hes_wcn_qmi_init(&q, &client, server, sizeof(server), UINT16_MAX));
	assert(q.peer_port == 99 && q.peer_node == 7 && !q.waiting);
	assert(!hes_wcn_qmi_request(NULL, tx, sizeof(tx)) && !hes_wcn_qmi_request(&q, NULL, 64));
	assert(!hes_wcn_qmi_decode(NULL, 48, &m) && !hes_wcn_qmi_decode(server, sizeof(server), &m));
	const size_t sizes[] = {44, 40, 6224, 80, 60, 52, 48};
	for (size_t i = 0; i < COUNT(handshake); ++i) {
		uint16_t txn = i ? (uint16_t)i : UINT16_MAX;
		assert(q.phase == handshake[i] && q.txn == txn);
		tx[0] = 0xcc;
		assert(!hes_wcn_qmi_request(&q, tx, sizes[i] - 1) && !q.waiting && tx[0] == 0xcc);
		size_t n = hes_wcn_qmi_request(&q, tx, sizes[i]);
		assert(n == sizes[i] && q.waiting && !hes_wcn_qmi_request(&q, tx, sizeof(tx)));
		assert(hes_wcn_qmi_decode(tx, n, &m));
		assert(m.type == HES_QMI_REQUEST && m.id == handshake[i] && m.txn == txn);
		assert(m.packet.src_port == client.port && m.packet.dst_port == q.peer_port);
		assert(!hes_wcn_qmi_response(&q, tx, n));
		assert(!hes_wcn_qmi_decode(tx, n, NULL));
		for (size_t j = 0; j < n; ++j)
			assert(!hes_wcn_qmi_decode(tx, j, &m));
		uint8_t *fields = tx + HES_QRTR_HEADER_BYTES + HES_QMI_HEADER_BYTES;
		if (m.id == HES_WLFW_BDF_DOWNLOAD) {
			size_t bytes = i == 2 ? HES_WLFW_BDF_BYTES : 1;
			assert(get32(fields + 7) == client.file_id && get32(fields + 14) == sizeof(bdf));
			assert(get32(fields + 21) == i - 2 && get16(fields + 28) == bytes);
			assert(!memcmp(fields + 30, bdf + q.acknowledged, bytes));
			assert(fields[33 + bytes] == (i == 3));
			fields[33 + bytes] ^= 1;
			assert(!hes_wcn_qmi_decode(tx, n, &m));
			fields[33 + bytes] ^= 1;
			put16(fields + 28, UINT16_MAX);
			assert(!hes_wcn_qmi_decode(tx, n, &m));
			put16(fields + 28, (uint16_t)bytes);
			put32(fields + 21, UINT32_MAX);
			assert(!hes_wcn_qmi_decode(tx, n, &m));
		} else if (m.id == HES_WLFW_M3_INFO) {
			assert(get64(fields + 3) == client.m3_dma && get32(fields + 14) == client.m3_size);
			fields[3] |= 1;
			assert(!hes_wcn_qmi_decode(tx, n, &m));
		}
		n = qmi_reply(rx, sizeof(rx), txn, handshake[i], false);
		assert(n && hes_wcn_qmi_decode(rx, n, &m) && !m.result && !m.error);
		assert(!hes_wcn_qmi_response(&q, NULL, n));
		for (size_t j = 0; j < n; ++j)
			assert(!hes_wcn_qmi_response(&q, rx, j));
		const size_t wrong[] = {8, 12, 24, 28, 32, 33, 35, 37, 39, 40, 42, 44};
		for (size_t j = 0; j < COUNT(wrong); ++j) {
			rx[wrong[j]] ^= 0x80;
			assert(!hes_wcn_qmi_response(&q, rx, n));
			rx[wrong[j]] ^= 0x80;
		}
		if (i == 1) {
			rx[46] = 2; /* duplicate result */
			assert(!hes_wcn_qmi_decode(rx, n, &m));
			rx[46] = 0x13; /* too short for a counted version */
			assert(!hes_wcn_qmi_decode(rx, n, &m));
			rx[46] = 0x11;
		}
		assert(q.waiting && q.txn == txn && q.phase == handshake[i]);
		assert(hes_wcn_qmi_response(&q, rx, n) && !q.waiting);
		assert(!hes_wcn_qmi_response(&q, rx, n));
		if (i == 2) assert(q.acknowledged == HES_WLFW_BDF_BYTES);
	}
	assert(q.phase == HES_WLFW_DONE && q.has_board && q.board_id == client.file_id);
	assert(q.acknowledged == sizeof(bdf) && !hes_wcn_qmi_request(&q, tx, sizeof(tx)));
	assert(hes_wcn_qmi_init(&q, &client, server, sizeof(server), 1));
	assert(hes_wcn_qmi_request(&q, tx, sizeof(tx)));
	size_t n = qmi_reply(rx, sizeof(rx), 1, HES_WLFW_IND_REGISTER, true);
	assert(hes_wcn_qmi_response(&q, rx, n) && q.phase == HES_WLFW_FAILED && q.error == 42);
	assert(!hes_wcn_qmi_request(&q, tx, sizeof(tx)));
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
	test_qrtr_compact();
	test_h4();
#ifdef HES_TEST_DRIVERS
	test_drivers();
	test_smmu();
	test_uart();
	puts("HES-W00 WCN7850: SMMU Stage-1 and QUP3 SE5 UART passed");
	if (hes_wcn_stage_plan) {
		test_stage_plan();
		test_stage_blobs();
		test_stage_ioctl();
		test_uart_divider();
		puts("HES-W00 WCN7850: reservations, staged blobs, Apple80211 and UART dividers passed");
	} else {
		puts("Staging tests skipped (link HesWcn7850StageProto.c)");
	}
	if (hes_wcn_qmi_init) {
		test_qmi_tlv();
		test_qmi();
		puts("HES-W00 WCN7850: QMI TLV, WLFW and segmented BDF passed");
	} else {
		puts("QMI tests skipped (link HesWcn7850Qmi.c)");
	}
	if (hes_wcn_bt_download) {
		test_bt_tlv();
		test_bt_fw();
		puts("HES-W00 WCN7850: Bluetooth TLV, EDL and firmware download passed");
	} else {
		puts("Bluetooth firmware tests skipped (link HesWcn7850BtFw.c)");
	}
#endif
	puts("HES-W00 WCN7850: PCIe, iATU, MHI, BHI/BHIe, QRTR and H4 passed");
	return 0;
}
