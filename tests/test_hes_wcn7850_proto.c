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
#pragma weak hes_wcn_qmi_fresh
#pragma weak hes_wcn_qmi_init
#pragma weak hes_wcn_qmi_server
#pragma weak hes_wcn_qmi_request
#pragma weak hes_wcn_qmi_response
#pragma weak hes_wcn_qmi_indication
#pragma weak hes_wcn_qmi_indication_id
#pragma weak hes_wcn_qmi_mem_type_supported
#pragma weak hes_wcn_qmi_mem_begin
#pragma weak hes_wcn_qmi_mem_next
#pragma weak hes_wcn_qmi_can_request
#pragma weak hes_wcn_qmi_awaiting_indication
#pragma weak hes_wcn_qmi_retire_memory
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
#pragma weak hes_wcn_bt_patch_parse
#pragma weak hes_wcn_bt_nvm_parse
#pragma weak hes_wcn_bt_edl
#pragma weak hes_wcn_bt_baud
#pragma weak hes_wcn_bt_fw_init
#pragma weak hes_wcn_bt_fw_next
#pragma weak hes_wcn_bt_fw_ack
#pragma weak hes_wcn_bt_download
#pragma weak hes_wcn_bt_setup_init
#pragma weak hes_wcn_bt_setup_run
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
	/* Independent full-PHY addresses from the SM8850P PCS window. Using
	 * the production offsets here would let a missing PCS +0x1000 pass. */
	case UINT64_C(0x01c07414): *out = f->phy_status; return true;
	case UINT64_C(0x01c07440): *out = f->phy_power_down; return true;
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

static size_t nvm_tag(uint8_t *file, size_t at, uint16_t id, uint16_t len,
                      const uint8_t *data)
{
	put16(file + at, id);
	put16(file + at + 2, len);
	memset(file + at + 4, 0, 8);
	if (len)
		memcpy(file + at + 12, data, len);
	return at + 12 + len;
}

static size_t nvm_finish(uint8_t *file, size_t end, bool outer4)
{
	size_t base = outer4 ? 8 : 4;
	assert(end > base);
	put32(file + base - 4, HES_BT_NVM | (uint32_t)(end - base) << 8);
	if (outer4)
		put32(file, 4U | (uint32_t)(end - 4) << 8);
	return end;
}

/* One direct type-2 NVM with HCI data[1] at file offset 243 (second segment),
 * BD_ADDR, deep-sleep and an unknown trailing tag. */
static size_t build_setup_nvm(uint8_t *file)
{
	static const uint8_t bd[6] = { 0x10, 0x20, 0x30, 0x40, 0x50, 0x60 };
	uint8_t pad[214];
	for (size_t i = 0; i < sizeof(pad); ++i)
		pad[i] = (uint8_t)(0x80 + i);
	size_t at = 4;
	at = nvm_tag(file, at, 0x55, sizeof(pad), pad);
	assert(at == 230);
	const uint8_t hci[5] = { 0x01, 0x00, 0x5a, 0xa5, 0x77 };
	at = nvm_tag(file, at, 17, sizeof(hci), hci);
	assert(at == 247);
	const uint8_t deep[2] = { 0x02, 0x33 };
	at = nvm_tag(file, at, 27, sizeof(deep), deep);
	assert(at == 261);
	at = nvm_tag(file, at, 2, sizeof(bd), bd);
	assert(at == 279);
	uint8_t tail[100];
	memset(tail, 0x5c, sizeof(tail));
	at = nvm_tag(file, at, 0x99, sizeof(tail), tail);
	assert(at == 391);
	return nvm_finish(file, at, false);
}

static size_t build_small_nvm(uint8_t *file, bool outer4)
{
	static const uint8_t bd[6] = { 0x10, 0x20, 0x30, 0x40, 0x50, 0x60 };
	const uint8_t hci[3] = { 0x01, 0x00, 0x00 };
	const uint8_t deep[1] = { 0x02 };
	size_t at = outer4 ? 8 : 4;
	at = nvm_tag(file, at, 2, sizeof(bd), bd);
	at = nvm_tag(file, at, 17, sizeof(hci), hci);
	at = nvm_tag(file, at, 27, sizeof(deep), deep);
	return nvm_finish(file, at, outer4);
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

	uint8_t bt_patch[30] = {0}, nvm_small[64] = {0}, nvm_outer[64] = {0};
	patch_image(bt_patch + 1, 29);
	const size_t nvm_small_len = build_small_nvm(nvm_small + 1, false);
	const size_t nvm_outer_len = build_small_nvm(nvm_outer + 1, true);
	assert(nvm_small_len == 50 && nvm_outer_len == 54);
	for (unsigned mode = 0; mode <= 3; ++mode) {
		bt_patch[1 + 14] = (uint8_t)mode;
		assert(hes_wcn_stage_blob(HES_WCN_BT_PATCH, bt_patch + 1, 29));
	}
	bt_patch[1 + 14] = 4;
	assert(!hes_wcn_stage_blob(HES_WCN_BT_PATCH, bt_patch + 1, 29));
	bt_patch[1 + 14] = 0;
	assert(hes_wcn_stage_blob(HES_WCN_BT_NVM, nvm_small + 1, nvm_small_len));
	assert(hes_wcn_stage_blob(HES_WCN_BT_NVM, nvm_outer + 1, nvm_outer_len));
	assert(!hes_wcn_stage_blob(HES_WCN_BT_NVM, nvm_small + 1, nvm_small_len - 1));
	assert(!hes_wcn_stage_blob(HES_WCN_BT_NVM, nvm_small + 1, nvm_small_len + 1));
	assert(!hes_wcn_stage_blob(HES_WCN_BT_NVM, nvm_small + 1, HES_WCN_BT_MAX + 1));
	nvm_small[1 + 34] = 0x80; /* HCI tag data[0]: in-band sleep */
	assert(!hes_wcn_stage_blob(HES_WCN_BT_NVM, nvm_small + 1, nvm_small_len));
	nvm_small[1 + 34] = 0x01;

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

enum setup_fault {
	SETUP_FAULT_NONE, SETUP_FAULT_NEGATIVE, SETUP_FAULT_WRONG_TYPE,
	SETUP_FAULT_TRUNCATED, SETUP_FAULT_TIMEOUT, SETUP_FAULT_LATE_VENDOR,
	SETUP_FAULT_CMD_STATUS_ERROR, SETUP_FAULT_CMD_STATUS_OK,
	SETUP_FAULT_WRONG_OPCODE, SETUP_FAULT_MALFORMED,
	SETUP_FAULT_TOO_MANY_IGNORED
};

struct fake_setup {
	uint32_t status, m_clk, s_clk, rx_irq;
	uint8_t tx[4 + UINT8_MAX];
	size_t tx_size, tx_sent;
	/* Flat RX byte FIFO: events are not padded or word-aligned. */
	uint8_t rx[1024];
	size_t rx_len, rx_pos;
	unsigned rx_chunk; /* 0 = natural 32-bit words; 1..4 = partial words */
	uint8_t cmds[20][4 + UINT8_MAX];
	size_t cmd_len[20];
	unsigned commands, sleeps;
	unsigned patch_segments, patch_mode, patch_seen;
	uint16_t bid_hi, bid_lo;
	unsigned fault_cmd;
	enum setup_fault fault;
	bool bdaddr_bad;
	unsigned stops, rests, rates;
	bool stop_fail, restart_fail, rate_fail;
	char order[16];
	size_t order_len;
};

static void setup_mark(struct fake_setup *s, char c)
{
	assert(s->order_len + 1 < sizeof(s->order));
	s->order[s->order_len++] = c;
}

static void setup_queue_event(struct fake_setup *s, const uint8_t *ev, size_t n)
{
	if (s->rx_pos == s->rx_len)
		s->rx_pos = s->rx_len = 0;
	assert(n && n <= sizeof(s->rx) - s->rx_len);
	memcpy(s->rx + s->rx_len, ev, n);
	s->rx_len += n;
}

static void setup_respond(struct fake_setup *s, unsigned idx,
                          const uint8_t *cmd, size_t len)
{
	const uint16_t op = get16(cmd + 1);
	const uint8_t *p = cmd + 4;
	const size_t plen = len - 4;
	const enum setup_fault fault = idx == s->fault_cmd ? s->fault : SETUP_FAULT_NONE;
	uint8_t ev[32] = {0};
	size_t n = 0;

	if (op == 0xfc48) {
		/* WCN7850 handles the baud command without a controller ACK. */
		setup_mark(s, 'B');
		return;
	}
	if (op == 0xfc17 && plen == 2 && p[0] == 0x14 && p[1] == 0) {
		static const uint8_t cc[] = { 4, 0x0e, 4, 1, 0x17, 0xfc, 0 };
		memcpy(ev, cc, sizeof(cc));
		n = sizeof(cc);
	} else if (op == 0x0c03 && !plen) {
		static const uint8_t cc[] = { 4, 0x0e, 4, 1, 0x03, 0x0c, 0 };
		memcpy(ev, cc, sizeof(cc));
		n = sizeof(cc);
	} else if (op == 0x1001 && !plen) {
		/* Independent Read Local Version reply, opcode 0x1001:
		 * status 0, hci_ver 0x0c, hci_rev 0x1234, lmp_ver 0x0d,
		 * manufacturer 0x001d, lmp_subver 0x5678. */
		static const uint8_t cc[] = {
			4, 0x0e, 12, 1, 0x01, 0x10,
			0x00, 0x0c, 0x34, 0x12, 0x0d, 0x1d, 0x00, 0x78, 0x56
		};
		memcpy(ev, cc, sizeof(cc));
		n = sizeof(cc);
	} else if (op == 0x1009 && !plen) {
		/* Independent Read BD_ADDR reply, opcode 0x1009. */
		static const uint8_t cc[] = {
			4, 0x0e, 10, 1, 0x09, 0x10,
			0x00, 0x10, 0x20, 0x30, 0x40, 0x50, 0x60
		};
		memcpy(ev, cc, sizeof(cc));
		n = sizeof(cc);
		if (s->bdaddr_bad)
			ev[n - 1] ^= 0x40;
	} else if (op == 0xfc00 && plen == 1 && p[0] == 0x23) {
		/* Board ID reply: cresp 0, rtype 0x23, 3 data bytes. */
		const uint8_t cc[] = {
			4, 0x0e, 8, 1, 0x00, 0xfc, 0x00, 0x23, 0x7f,
			(uint8_t)s->bid_hi, (uint8_t)s->bid_lo
		};
		memcpy(ev, cc, sizeof(cc));
		n = sizeof(cc);
	} else if (op == 0xfc00 && plen == 1 && p[0] == 0x20) {
		static const uint8_t cc[] = {
			4, 0x0e, 8, 1, 0x00, 0xfc, 0x00, 0x20, 2, 'T', '1'
		};
		memcpy(ev, cc, sizeof(cc));
		n = sizeof(cc);
	} else if (op == 0xfc00 && plen >= 3 && p[0] == 0x1e) {
		bool patch = s->patch_seen < s->patch_segments;
		unsigned seg = patch ? s->patch_seen++ : 0;
		if (patch && (s->patch_mode == 1 || s->patch_mode == 3) &&
		    seg + 1 < s->patch_segments && p[1] == 243)
			return;
		static const uint8_t cc[] = { 4, 0x0e, 5, 1, 0x00, 0xfc, 0x00, 0x1e };
		memcpy(ev, cc, sizeof(cc));
		n = sizeof(cc);
	} else {
		assert(!"unexpected setup command");
		return;
	}

	if (fault == SETUP_FAULT_TIMEOUT)
		return;
	if (fault == SETUP_FAULT_MALFORMED) {
		static const uint8_t bad[] = { 1, 0x34, 0x12, 0 };
		setup_queue_event(s, bad, sizeof(bad));
		return;
	}
	if (fault == SETUP_FAULT_TOO_MANY_IGNORED) {
		static const uint8_t mismatch[] = { 4, 0x0e, 4, 1, 0x34, 0x12, 0 };
		for (unsigned i = 0; i < 8; ++i)
			setup_queue_event(s, mismatch, sizeof(mismatch));
	}
	if (fault == SETUP_FAULT_LATE_VENDOR) {
		/* 5-byte event immediately followed by the awaited 8-byte CC. */
		static const uint8_t vendor[] = { 4, 0xff, 2, 0x92, 1 };
		setup_queue_event(s, vendor, sizeof(vendor));
	}
	if (fault == SETUP_FAULT_CMD_STATUS_ERROR) {
		const uint8_t cs[] = { 4, 0x0f, 4, 1, 1, cmd[1], cmd[2] };
		setup_queue_event(s, cs, sizeof(cs));
		return;
	}
	if (fault == SETUP_FAULT_CMD_STATUS_OK) {
		const uint8_t cs[] = { 4, 0x0f, 4, 0, 1, cmd[1], cmd[2] };
		setup_queue_event(s, cs, sizeof(cs));
	}
	if (fault == SETUP_FAULT_WRONG_OPCODE) {
		static const uint8_t wrong[] = { 4, 0x0e, 4, 1, 0x34, 0x12, 0 };
		setup_queue_event(s, wrong, sizeof(wrong));
	}
	if (fault == SETUP_FAULT_NEGATIVE)
		ev[6] = 1;
	if (fault == SETUP_FAULT_WRONG_TYPE)
		ev[7] ^= 0x01;
	if (fault == SETUP_FAULT_TRUNCATED && n > 4) {
		--n;
		--ev[2];
	}
	setup_queue_event(s, ev, n);
}

static bool setup_read(void *ctx, uint64_t pa, uint32_t *v)
{
	struct fake_setup *s = ctx;
	if (pa >= HES_WCN_GCC_QUP3 && pa <= HES_WCN_GCC_QUP3 + 0x1c) {
		*v = 1;
		return true;
	}
	if (pa == HES_WCN_GCC_SE5) {
		*v = 1;
		return true;
	}
	if (pa == HES_WCN_QUP3_BASE + 4) {
		*v = 1;
		return true;
	}
	switch (pa - HES_WCN_BT_UART_BASE) {
	case 0x40: *v = s->status; break;
	case 0x48: *v = s->m_clk; break;
	case 0x4c: *v = s->s_clk; break;
	case 0x68: *v = 0x200; break;
	case 0x260: case 0x284: *v = 0x4380e; break;
	case 0x264: case 0x288: *v = 0xc3e0e; break;
	case 0x268: case 0x28c: *v = 8; break;
	case 0x630: *v = 1U << 27; break;
	case 0x64: case 0x258: case 0x25c: case 0x26c: case 0x280:
	case 0x610: case 0x800: *v = 0; break;
	case 0x640: *v = s->rx_irq; break;
	case 0x804: {
		size_t bytes = s->rx_len - s->rx_pos;
		if (s->rx_chunk) {
			unsigned valid = bytes ? (unsigned)bytes : 0;
			if (valid > s->rx_chunk)
				valid = s->rx_chunk;
			*v = valid ? (1U | 0x80000000U | (valid << 28)) : 0;
			break;
		}
		*v = (uint32_t)((bytes + 3) / 4);
		if (*v == 1) {
			unsigned valid = (unsigned)(bytes % 4);
			if (!valid)
				valid = 4;
			*v |= 0x80000000U | (valid << 28);
		}
		break;
	}
	case 0x780: {
		size_t bytes = s->rx_len - s->rx_pos;
		assert(bytes);
		size_t take = 4;
		if (bytes < take)
			take = bytes;
		if (s->rx_chunk && s->rx_chunk < take)
			take = s->rx_chunk;
		*v = 0;
		for (size_t i = 0; i < take; ++i)
			*v |= (uint32_t)s->rx[s->rx_pos++] << (8 * i);
		break;
	}
	default: return false;
	}
	return true;
}

static bool setup_write(void *ctx, uint64_t pa, uint32_t v)
{
	struct fake_setup *s = ctx;
	switch (pa - HES_WCN_BT_UART_BASE) {
	case 0x270:
		assert(v && v <= sizeof(s->tx) && s->tx_sent == s->tx_size);
		s->tx_size = v;
		s->tx_sent = 0;
		return true;
	case 0x600:
		assert(v == (1U << 27) && s->tx_size);
		return true;
	case 0x700:
		assert(s->tx_sent < s->tx_size);
		for (unsigned i = 0; i < 4 && s->tx_sent < s->tx_size; ++i, v >>= 8)
			s->tx[s->tx_sent++] = (uint8_t)v;
		assert(!v);
		if (s->tx_sent == s->tx_size) {
			assert(s->commands < COUNT(s->cmds));
			memcpy(s->cmds[s->commands], s->tx, s->tx_size);
			s->cmd_len[s->commands] = s->tx_size;
			setup_respond(s, ++s->commands, s->tx, s->tx_size);
		}
		return true;
	default: return false;
	}
}

static void setup_sleep(void *ctx, unsigned ms)
{
	struct fake_setup *s = ctx;
	s->sleeps += ms;
}

static bool setup_rate(const struct hes_wcn_bt_io *io, uint32_t baud)
{
	struct fake_setup *s = io->ctx;
	assert(baud == 3000000U);
	assert(s->stops == 1 && s->rests == 0);
	assert(!(s->status & ((1U << 0) | (1U << 12))));
	setup_mark(s, 'F');
	++s->rates;
	return !s->rate_fail;
}

static bool setup_stop(void *ctx)
{
	struct fake_setup *s = ctx;
	++s->stops;
	setup_mark(s, 'S');
	if (s->stop_fail)
		return false;
	s->status = 0;
	return true;
}

static bool setup_restart(void *ctx)
{
	struct fake_setup *s = ctx;
	++s->rests;
	setup_mark(s, 'R');
	if (s->restart_fail)
		return false;
	s->status = 1U << 12;
	return true;
}

static bool setup_trial(const uint8_t *patch, size_t patch_len,
                        const uint8_t *nvm, size_t nvm_len,
                        unsigned patch_segments, unsigned patch_mode,
                        unsigned fault_cmd, enum setup_fault fault,
                        struct hes_wcn_bt_setup *out, struct fake_setup *s)
{
	*out = (struct hes_wcn_bt_setup){0};
	*s = (struct fake_setup){
		.status = 1U << 12, .m_clk = 0x11, .s_clk = 0x11,
		.patch_segments = patch_segments, .patch_mode = patch_mode,
		.bid_hi = 0x12, .bid_lo = 0x34, .fault_cmd = fault_cmd,
		.fault = fault
	};
	struct hes_wcn_bt_io io = { s, setup_read, setup_write, setup_sleep };
	const struct hes_wcn_bt_uart_lifecycle life = { s, setup_stop, setup_restart };
	assert(hes_wcn_bt_setup_init(out, patch, patch_len, nvm, nvm_len));
	return hes_wcn_bt_setup_run(out, &io, setup_rate, &life);
}

static void test_bt_nvm(void)
{
	uint8_t nvm[512] = {0}, copy[512] = {0}, outer[64] = {0};
	struct hes_wcn_bt_nvm v;
	const size_t n = build_setup_nvm(nvm);
	assert(hes_wcn_bt_nvm_parse(nvm, n, &v));
	assert(v.file == nvm && v.size == n && v.set_offset == 4 &&
	       v.set_size == n - 4 && v.has_bdaddr);
	const uint8_t bd[6] = { 0x10, 0x20, 0x30, 0x40, 0x50, 0x60 };
	assert(!memcmp(v.bdaddr, bd, 6));
	assert(v.bdaddr[5] != 0);

	const size_t o = build_small_nvm(outer, true);
	assert(hes_wcn_bt_nvm_parse(outer, o, &v));
	assert(v.size == o && v.set_offset == 8 && v.set_size == o - 8 &&
	       v.has_bdaddr && !memcmp(v.bdaddr, bd, 6));
	assert(hes_wcn_bt_nvm_parse(outer, o - 1, &v) == false);
	assert(hes_wcn_bt_nvm_parse(outer, 4, &v) == false);
	assert(hes_wcn_bt_nvm_parse(NULL, o, &v) == false);
	assert(hes_wcn_bt_nvm_parse(outer, o, NULL) == false);
	assert(hes_wcn_bt_nvm_parse(nvm, 0, &v) == false);
	assert(hes_wcn_bt_nvm_parse(nvm, SIZE_MAX, &v) == false);

	memcpy(copy, nvm, n);
	put16(copy + 4 + 2, 300); /* first tag overruns declared set */
	assert(!hes_wcn_bt_nvm_parse(copy, n, &v));
	memcpy(copy, nvm, n);
	put16(copy + 4 + 2, 0); /* zero-length tag */
	assert(!hes_wcn_bt_nvm_parse(copy, n, &v));

	/* Known tag offset walk: BD at 273, HCI data at 242, deep at 259. */
	memcpy(copy, nvm, n);
	copy[242] |= 0x80; /* in-band sleep requested by file */
	assert(!hes_wcn_bt_nvm_parse(copy, n, &v));
	memcpy(copy, nvm, n);
	copy[259] |= 0x01; /* deep sleep requested by file */
	assert(!hes_wcn_bt_nvm_parse(copy, n, &v));

	/* BD_ADDR length must be exactly 6. */
	uint8_t small[128] = {0};
	size_t at = nvm_tag(small, 4, 2, 5, bd);
	nvm_finish(small, at, false);
	assert(!hes_wcn_bt_nvm_parse(small, at, &v));
	/* HCI tag shorter than 3 and deep-sleep tag with no data. */
	memset(small, 0, sizeof(small));
	at = nvm_tag(small, 4, 17, 2, bd);
	nvm_finish(small, at, false);
	assert(!hes_wcn_bt_nvm_parse(small, at, &v));
	memset(small, 0, sizeof(small));
	at = nvm_tag(small, 4, 27, 0, NULL);
	put32(small, HES_BT_NVM | (uint32_t)(at - 4) << 8);
	assert(!hes_wcn_bt_nvm_parse(small, at, &v));
	/* Duplicate critical tags are deterministic format errors, not
	 * last-tag-wins, for BD_ADDR, HCI and deep-sleep. */
	const uint8_t hci_data[3] = { 0x01, 0x00, 0x00 };
	const uint8_t deep_data[1] = { 0x02 };
	memset(small, 0, sizeof(small));
	at = nvm_tag(small, 4, 2, 6, bd);
	at = nvm_tag(small, at, 2, 6, bd);
	nvm_finish(small, at, false);
	assert(!hes_wcn_bt_nvm_parse(small, at, &v));
	memset(small, 0, sizeof(small));
	at = nvm_tag(small, 4, 17, 3, hci_data);
	at = nvm_tag(small, at, 17, 3, hci_data);
	nvm_finish(small, at, false);
	assert(!hes_wcn_bt_nvm_parse(small, at, &v));
	memset(small, 0, sizeof(small));
	at = nvm_tag(small, 4, 27, 1, deep_data);
	at = nvm_tag(small, at, 27, 1, deep_data);
	nvm_finish(small, at, false);
	assert(!hes_wcn_bt_nvm_parse(small, at, &v));

	/* Outer type 4 supports only one nested type-2 set filling its entire
	 * payload; unknown/extra sets and trailing bytes are rejected. */
	memset(small, 0, sizeof(small));
	at = nvm_tag(small, 8, 2, 6, bd);
	put32(small + 4, 1U | (uint32_t)(at - 8) << 8);
	put32(small, 4U | (uint32_t)(at - 4) << 8);
	assert(!hes_wcn_bt_nvm_parse(small, at, &v));
	memset(small, 0, sizeof(small));
	at = nvm_tag(small, 8, 2, 6, bd);
	put32(small + 4, HES_BT_NVM | (uint32_t)(at - 7) << 8);
	put32(small, 4U | (uint32_t)(at - 4) << 8);
	assert(!hes_wcn_bt_nvm_parse(small, at, &v));
	uint8_t outer_tail[64] = {0};
	memcpy(outer_tail, outer, o);
	outer_tail[o] = 0xff;
	put32(outer_tail, 4U | (uint32_t)(o + 1 - 4) << 8);
	assert(!hes_wcn_bt_nvm_parse(outer_tail, o + 1, &v));
	uint8_t outer_sets[128] = {0};
	const size_t first_set = build_small_nvm(outer_sets, true);
	const size_t second_set = first_set + 8; /* trailing nested set header/data */
	put32(outer_sets + first_set, 1U | 4U << 8); /* unknown nested set type */
	put32(outer_sets, 4U | (uint32_t)(second_set - 4) << 8);
	assert(!hes_wcn_bt_nvm_parse(outer_sets, second_set, &v));
	/* Truncated nested set header/tail and overflow declarations. */
	uint8_t outer_trunc[64] = {0};
	memcpy(outer_trunc, outer, o);
	put32(outer_trunc, 4U | (uint32_t)(o - 1 - 4) << 8);
	assert(!hes_wcn_bt_nvm_parse(outer_trunc, o - 1, &v));
	memcpy(outer_trunc, outer, o);
	put32(outer_trunc + 4, HES_BT_NVM | 0x00ffffU << 8);
	assert(!hes_wcn_bt_nvm_parse(outer_trunc, o, &v));

	struct hes_wcn_bt_tlv t;
	uint8_t patch[32] = {0};
	patch_image(patch, sizeof(patch));
	for (unsigned mode = 0; mode <= 3; ++mode) {
		patch[14] = (uint8_t)mode;
		assert(hes_wcn_bt_patch_parse(patch, sizeof(patch), &t) &&
		       t.type == HES_BT_PATCH && t.file == patch);
	}
	patch[14] = 4;
	assert(!hes_wcn_bt_patch_parse(patch, sizeof(patch), &t));
	patch[14] = 0xff;
	assert(!hes_wcn_bt_patch_parse(patch, sizeof(patch), &t));
	patch[14] = 0;
	assert(!hes_wcn_bt_patch_parse(patch, sizeof(patch) - 1, &t));
	patch[0] = HES_BT_NVM;
	assert(!hes_wcn_bt_patch_parse(patch, sizeof(patch), &t));
}

static void test_bt_setup(void)
{
	uint8_t patch[244] = {0}, nvm[512] = {0};
	patch_image(patch, sizeof(patch));
	const size_t nvm_len = build_setup_nvm(nvm);
	struct hes_wcn_bt_setup st;
	struct fake_setup s;

	/* Malformed envelopes/tags fail initialization. */
	assert(!hes_wcn_bt_setup_init(NULL, patch, sizeof(patch), nvm, nvm_len));
	assert(!hes_wcn_bt_setup_init(&st, patch, sizeof(patch) - 1, nvm, nvm_len));
	assert(!hes_wcn_bt_setup_init(&st, patch, sizeof(patch), nvm, nvm_len - 1));
	uint8_t bad_patch[244];
	memcpy(bad_patch, patch, sizeof(patch));
	bad_patch[14] = 4;
	assert(!hes_wcn_bt_setup_init(&st, bad_patch, sizeof(bad_patch), nvm, nvm_len));
	uint8_t bad_nvm[512];
	memcpy(bad_nvm, nvm, nvm_len);
	bad_nvm[242] |= 0x80;
	assert(!hes_wcn_bt_setup_init(&st, patch, sizeof(patch), bad_nvm, nvm_len));
	memcpy(bad_nvm, nvm, nvm_len);
	bad_nvm[259] |= 0x01;
	assert(!hes_wcn_bt_setup_init(&st, patch, sizeof(patch), bad_nvm, nvm_len));
	/* Generic NVM without address metadata parses, but combined setup
	 * requires exactly one expected address so the final check cannot
	 * silently become unverifiable. */
	uint8_t no_bd[64] = {0};
	const uint8_t no_bd_hci[3] = { 0x01, 0x00, 0x00 };
	const uint8_t no_bd_deep[1] = { 0x02 };
	size_t no_bd_at = nvm_tag(no_bd, 4, 17, 3, no_bd_hci);
	no_bd_at = nvm_tag(no_bd, no_bd_at, 27, 1, no_bd_deep);
	no_bd_at = nvm_finish(no_bd, no_bd_at, false);
	struct hes_wcn_bt_nvm parsed_nvm;
	assert(hes_wcn_bt_nvm_parse(no_bd, no_bd_at, &parsed_nvm));
	assert(!parsed_nvm.has_bdaddr);
	assert(!hes_wcn_bt_setup_init(&st, patch, sizeof(patch), no_bd, no_bd_at));

	/* Two-image success, source ordering and one local rate switch. */
	assert(setup_trial(patch, sizeof(patch), nvm, nvm_len, 2, 0, 0,
	                   SETUP_FAULT_NONE, &st, &s));
	assert(st.done && !st.failed && st.phase == HES_BT_SETUP_DONE);
	assert(st.patch_sent == 2 && st.nvm_sent == 2 && st.board_id == 0x1234);
	assert(st.bdaddr_match);
	assert(s.commands == 11 && s.rates == 1 && s.stops == 1 && s.rests == 1);
	assert(s.order_len == 4 && !memcmp(s.order, "BSFR", 4));
	assert(s.sleeps == 20); /* baud settle 10 ms + patch-to-NVM 10 ms */
	/* Known independent wire bytes and command order. */
	const uint8_t baud_cmd[] = { 1, 0x48, 0xfc, 1, 0x0e };
	const uint8_t board_cmd[] = { 1, 0, 0xfc, 1, 0x23 };
	const uint8_t logging_cmd[] = { 1, 0x17, 0xfc, 2, 0x14, 0 };
	const uint8_t reset_cmd[] = { 1, 0x03, 0x0c, 0 };
	const uint8_t build_cmd[] = { 1, 0, 0xfc, 1, 0x20 };
	const uint8_t lver_cmd[] = { 1, 0x01, 0x10, 0 };
	const uint8_t bdaddr_cmd[] = { 1, 0x09, 0x10, 0 };
	const uint16_t order[] = {
		0xfc48, 0xfc00, 0xfc00, 0xfc00, 0xfc00, 0xfc00,
		0xfc17, 0x0c03, 0xfc00, 0x1001, 0x1009
	};
	for (unsigned i = 0; i < COUNT(order); ++i)
		assert(get16(s.cmds[i] + 1) == order[i]);
	assert(s.cmd_len[0] == sizeof(baud_cmd) &&
	       !memcmp(s.cmds[0], baud_cmd, sizeof(baud_cmd)));
	assert(s.cmd_len[3] == sizeof(board_cmd) &&
	       !memcmp(s.cmds[3], board_cmd, sizeof(board_cmd)));
	assert(s.cmd_len[6] == sizeof(logging_cmd) &&
	       !memcmp(s.cmds[6], logging_cmd, sizeof(logging_cmd)));
	assert(s.cmd_len[7] == sizeof(reset_cmd) &&
	       !memcmp(s.cmds[7], reset_cmd, sizeof(reset_cmd)));
	assert(s.cmd_len[8] == sizeof(build_cmd) &&
	       !memcmp(s.cmds[8], build_cmd, sizeof(build_cmd)));
	assert(s.cmd_len[9] == sizeof(lver_cmd) &&
	       !memcmp(s.cmds[9], lver_cmd, sizeof(lver_cmd)));
	assert(s.cmd_len[10] == sizeof(bdaddr_cmd) &&
	       !memcmp(s.cmds[10], bdaddr_cmd, sizeof(bdaddr_cmd)));

	/* NVM wire copy mutates only WCN3991+ HCI baud byte; both images
	 * otherwise carry the complete file bytes including envelopes. */
	assert(s.cmd_len[1] == 6 + 243 && s.cmd_len[2] == 6 + 1);
	assert(s.cmds[1][4] == 0x1e && s.cmds[1][5] == 243);
	assert(!memcmp(s.cmds[1] + 6, patch, 243));
	assert(s.cmds[2][6] == patch[243]);
	assert(s.cmd_len[4] == 6 + 243 && s.cmd_len[5] == 6 + 148);
	assert(s.cmds[4][4] == 0x1e && s.cmds[4][5] == 243);
	assert(s.cmds[5][4] == 0x1e && s.cmds[5][5] == 148);
	assert(!memcmp(s.cmds[4] + 6, nvm, 243));
	assert(!memcmp(s.cmds[5] + 6 + 1, nvm + 244, 147));
	assert(s.cmds[5][6] == 0x0e); /* HCI data[1] at offset 243 */
	assert(s.cmds[4][6 + 242] == 0x01); /* HCI data[0], sleep bit kept clear */
	assert(s.cmds[5][6 + (259 - 243)] == 0x02); /* deep-sleep byte unchanged */
	assert(nvm[242] == 0x01 && nvm[243] == 0x00 && nvm[259] == 0x02);
	assert(!hes_wcn_bt_setup_run(&st, NULL, setup_rate, NULL));

	/* A valid 0x1009 reply with a different address fails the final check. */
	{
		struct hes_wcn_bt_io io = { &s, setup_read, setup_write, setup_sleep };
		const struct hes_wcn_bt_uart_lifecycle life = { &s, setup_stop, setup_restart };
		s = (struct fake_setup){
			.status = 1U << 12, .m_clk = 0x11, .s_clk = 0x11,
			.patch_segments = 2, .patch_mode = 0, .bdaddr_bad = true
		};
		assert(hes_wcn_bt_setup_init(&st, patch, sizeof(patch), nvm, nvm_len));
		assert(!hes_wcn_bt_setup_run(&st, &io, setup_rate, &life));
		assert(st.failed && !st.done && st.phase == HES_BT_SETUP_BDADDR);
		assert(!st.bdaddr_match && st.patch_sent == 2 && st.nvm_sent == 2);
		assert(s.commands == 11 && s.stops == 1 && s.rates == 1 && s.rests == 1);
	}

	/* Patch download modes 1 and 3 skip intermediate full segments, wait
	 * for the final segment, and never alter the signed patch bytes. */
	uint8_t patch3[610] = {0};
	patch_image(patch3, sizeof(patch3));
	for (unsigned mode = 1; mode <= 3; mode += 2) {
		patch3[14] = (uint8_t)mode;
		assert(setup_trial(patch3, sizeof(patch3), nvm, nvm_len, 3,
		                   mode, 0, SETUP_FAULT_NONE, &st, &s));
		assert(st.done && st.patch_sent == 3 && s.commands == 12);
		assert(s.patch_seen == 3 && s.rates == 1);
		assert(!memcmp(patch3 + 14, &mode, 1));
	}
	patch3[14] = 2;
	assert(setup_trial(patch3, sizeof(patch3), nvm, nvm_len, 3, 2, 0,
	                   SETUP_FAULT_NONE, &st, &s));
	assert(st.done && st.patch_sent == 3 && s.commands == 12);

	/* Negative, malformed, truncated, timed-out and out-of-order replies
	 * fail deterministically at the exact phase and retain progress. */
	struct {
		unsigned cmd;
		enum setup_fault fault;
		enum hes_wcn_bt_setup_phase phase;
		size_t patch_sent, nvm_sent;
	} const failures[] = {
		{ 2, SETUP_FAULT_NEGATIVE, HES_BT_SETUP_PATCH, 1, 0 },
		{ 2, SETUP_FAULT_WRONG_TYPE, HES_BT_SETUP_PATCH, 1, 0 },
		{ 2, SETUP_FAULT_TRUNCATED, HES_BT_SETUP_PATCH, 1, 0 },
		{ 2, SETUP_FAULT_TIMEOUT, HES_BT_SETUP_PATCH, 1, 0 },
		{ 2, SETUP_FAULT_MALFORMED, HES_BT_SETUP_PATCH, 1, 0 },
		{ 2, SETUP_FAULT_CMD_STATUS_ERROR, HES_BT_SETUP_PATCH, 1, 0 },
		{ 2, SETUP_FAULT_TOO_MANY_IGNORED, HES_BT_SETUP_PATCH, 1, 0 },
		{ 4, SETUP_FAULT_NEGATIVE, HES_BT_SETUP_BOARD_ID, 2, 0 },
		{ 4, SETUP_FAULT_WRONG_TYPE, HES_BT_SETUP_BOARD_ID, 2, 0 },
		{ 4, SETUP_FAULT_TRUNCATED, HES_BT_SETUP_BOARD_ID, 2, 0 },
		{ 5, SETUP_FAULT_NEGATIVE, HES_BT_SETUP_NVM, 2, 1 },
		{ 5, SETUP_FAULT_TRUNCATED, HES_BT_SETUP_NVM, 2, 1 },
		{ 6, SETUP_FAULT_NEGATIVE, HES_BT_SETUP_NVM, 2, 2 },
		{ 7, SETUP_FAULT_NEGATIVE, HES_BT_SETUP_LOGGING, 2, 2 },
		{ 8, SETUP_FAULT_NEGATIVE, HES_BT_SETUP_RESET, 2, 2 },
		{ 8, SETUP_FAULT_TRUNCATED, HES_BT_SETUP_RESET, 2, 2 },
		{ 9, SETUP_FAULT_WRONG_TYPE, HES_BT_SETUP_BUILD_INFO, 2, 2 },
		{ 9, SETUP_FAULT_TRUNCATED, HES_BT_SETUP_BUILD_INFO, 2, 2 },
		{ 10, SETUP_FAULT_NEGATIVE, HES_BT_SETUP_LOCAL_VERSION, 2, 2 },
		{ 10, SETUP_FAULT_TRUNCATED, HES_BT_SETUP_LOCAL_VERSION, 2, 2 },
		{ 11, SETUP_FAULT_NEGATIVE, HES_BT_SETUP_BDADDR, 2, 2 },
		{ 11, SETUP_FAULT_TRUNCATED, HES_BT_SETUP_BDADDR, 2, 2 },
	};
	for (size_t i = 0; i < COUNT(failures); ++i) {
		assert(!setup_trial(patch, sizeof(patch), nvm, nvm_len, 2, 0,
		                    failures[i].cmd, failures[i].fault, &st, &s));
		assert(st.failed && !st.done && st.phase == failures[i].phase);
		assert(st.patch_sent == failures[i].patch_sent &&
		       st.nvm_sent == failures[i].nvm_sent);
	}
	/* Late vendor event, unordered wrong-opcode CC, and Command Status
	 * success are ignored before the matching Command Complete. */
	const enum setup_fault tolerated[] = {
		SETUP_FAULT_LATE_VENDOR, SETUP_FAULT_WRONG_OPCODE,
		SETUP_FAULT_CMD_STATUS_OK
	};
	for (size_t i = 0; i < COUNT(tolerated); ++i) {
		assert(setup_trial(patch, sizeof(patch), nvm, nvm_len, 2, 0, 2,
		                   tolerated[i], &st, &s));
		assert(st.done && s.commands == 11);
	}

	/* Owner UART lifecycle is mandatory and brackets the only rate hook. */
	{
		struct hes_wcn_bt_setup bad = {0};
		struct hes_wcn_bt_io io = { &s, setup_read, setup_write, setup_sleep };
		s = (struct fake_setup){ .status = 1U << 12, .m_clk = 0x11, .s_clk = 0x11 };
		assert(hes_wcn_bt_setup_init(&bad, patch, sizeof(patch), nvm, nvm_len));
		assert(!hes_wcn_bt_setup_run(&bad, &io, setup_rate, NULL));
		assert(bad.failed && !bad.done && bad.started && !s.commands && !s.rates);
		assert(hes_wcn_bt_setup_init(&bad, patch, sizeof(patch), nvm, nvm_len));
		assert(!hes_wcn_bt_setup_run(&bad, NULL, setup_rate, NULL));
		assert(bad.failed && !s.commands);
		assert(hes_wcn_bt_setup_init(&bad, patch, sizeof(patch), nvm, nvm_len));
		const struct hes_wcn_bt_uart_lifecycle no_stop = { &s, NULL, setup_restart };
		assert(!hes_wcn_bt_setup_run(&bad, &io, setup_rate, &no_stop));
		assert(bad.failed && !s.commands);
	}
	const struct {
		bool stop_fail, restart_fail, rate_fail;
		unsigned stops, rates, rests;
	} life_fail[] = {
		{ true, false, false, 1, 0, 0 },
		{ false, false, true, 1, 1, 0 },
		{ false, true, false, 1, 1, 1 },
	};
	for (size_t i = 0; i < COUNT(life_fail); ++i) {
		struct hes_wcn_bt_io io = { &s, setup_read, setup_write, setup_sleep };
		const struct hes_wcn_bt_uart_lifecycle life = { &s, setup_stop, setup_restart };
		s = (struct fake_setup){
			.status = 1U << 12, .m_clk = 0x11, .s_clk = 0x11,
			.patch_segments = 2, .stop_fail = life_fail[i].stop_fail,
			.restart_fail = life_fail[i].restart_fail,
			.rate_fail = life_fail[i].rate_fail
		};
		assert(hes_wcn_bt_setup_init(&st, patch, sizeof(patch), nvm, nvm_len));
		assert(!hes_wcn_bt_setup_run(&st, &io, setup_rate, &life));
		assert(st.failed && !st.done && st.phase == HES_BT_SETUP_SWITCH);
		assert(st.patch_sent == 0 && st.nvm_sent == 0 && s.commands == 1);
		assert(s.stops == life_fail[i].stops && s.rates == life_fail[i].rates &&
		       s.rests == life_fail[i].rests);
		assert(s.order_len == life_fail[i].stops + life_fail[i].rates +
		       life_fail[i].rests + 1);
	}
	/* Inactive or nonempty inherited UART fails before baud is sent. */
	{
		struct hes_wcn_bt_io io = { &s, setup_read, setup_write, setup_sleep };
		const struct hes_wcn_bt_uart_lifecycle life = { &s, setup_stop, setup_restart };
		s = (struct fake_setup){ .status = 0, .m_clk = 0x11, .s_clk = 0x11 };
		assert(hes_wcn_bt_setup_init(&st, patch, sizeof(patch), nvm, nvm_len));
		assert(!hes_wcn_bt_setup_run(&st, &io, setup_rate, &life));
		assert(st.failed && !st.done && st.phase == HES_BT_SETUP_READY);
		assert(!s.commands && !s.stops && !s.rates && !s.rests);
	}
}

static void test_bt_stream(void)
{
	struct fake_setup s = {
		.status = 1U << 12, .m_clk = 0x11, .s_clk = 0x11
	};
	struct hes_wcn_bt_io io = { &s, setup_read, NULL, setup_sleep };
	struct hes_wcn_bt_rx rx;
	uint8_t ev[HES_WCN_BT_STREAM_BYTES];

	hes_wcn_bt_rx_init(NULL);
	hes_wcn_bt_rx_init(&rx);
	assert(!rx.used && !rx.poisoned);

	/* Exact independent flat-FIFO case: 5-byte late vendor event followed
	 * by 8-byte CC share the second 32-bit RX word. */
	const uint8_t late_cc[] = {
		4, 0xff, 2, 0x92, 1,
		4, 0x0e, 5, 1, 0x00, 0xfc, 0x00, 0x1e
	};
	setup_queue_event(&s, late_cc, sizeof(late_cc));
	assert(hes_wcn_bt_uart_event_stream(&io, &rx, ev, sizeof(ev)) == 5);
	assert(!memcmp(ev, late_cc, 5));
	assert(rx.used == 3 && !rx.poisoned); /* 3 bytes of CC carried */
	unsigned sleeps = s.sleeps;
	assert(hes_wcn_bt_uart_event_stream(&io, &rx, ev, sizeof(ev)) == 8);
	assert(!memcmp(ev, late_cc + 5, 8));
	assert(s.rx_pos == sizeof(late_cc) && !rx.used && !rx.poisoned);
	assert(s.sleeps == sleeps);

	/* Carry persists across waits even when the FIFO is already empty:
	 * 5-byte event + complete 3-byte event fit in two words. */
	static const uint8_t carry[] = {
		4, 0xff, 2, 0x92, 1,
		4, 0xff, 0
	};
	setup_queue_event(&s, carry, sizeof(carry));
	hes_wcn_bt_rx_init(&rx);
	assert(hes_wcn_bt_uart_event_stream(&io, &rx, ev, sizeof(ev)) == 5);
	assert(s.rx_pos == sizeof(carry) && s.rx_len == sizeof(carry));
	assert(rx.used == 3 && !rx.poisoned);
	size_t pos = s.rx_pos;
	sleeps = s.sleeps;
	assert(hes_wcn_bt_uart_event_stream(&io, &rx, ev, sizeof(ev)) == 3);
	assert(!memcmp(ev, carry + 5, 3));
	assert(s.rx_pos == pos && s.sleeps == sleeps && !rx.used);
	/* Empty FIFO timeout poisons this stream session permanently. */
	assert(!hes_wcn_bt_uart_event_stream(&io, &rx, ev, sizeof(ev)));
	assert(rx.poisoned && s.sleeps > sleeps && s.sleeps - sleeps <= 100);
	setup_queue_event(&s, late_cc, 5);
	assert(!hes_wcn_bt_uart_event_stream(&io, &rx, ev, sizeof(ev)));

	/* Maximum 258-byte event followed by coalesced short events. */
	s.rx_pos = s.rx_len = 0;
	uint8_t big[HES_WCN_BT_STREAM_BYTES] = {0};
	big[0] = 4;
	big[1] = 0xff;
	big[2] = UINT8_MAX;
	for (unsigned i = 3; i < sizeof(big); ++i)
		big[i] = (uint8_t)(i * 7U + 3U);
	static const uint8_t short_ev[] = { 4, 0xff, 2, 0x92, 1 };
	static const uint8_t lver[] = {
		4, 0x0e, 12, 1, 0x01, 0x10,
		0x00, 0x0c, 0x34, 0x12, 0x0d, 0x1d, 0x00, 0x78, 0x56
	};
	setup_queue_event(&s, big, sizeof(big));
	setup_queue_event(&s, short_ev, sizeof(short_ev));
	setup_queue_event(&s, lver, sizeof(lver));
	hes_wcn_bt_rx_init(&rx);
	assert(hes_wcn_bt_uart_event_stream(&io, &rx, ev, sizeof(ev)) ==
	       sizeof(big));
	assert(!memcmp(ev, big, sizeof(big)));
	assert(!rx.poisoned);
	assert(hes_wcn_bt_uart_event_stream(&io, &rx, ev, sizeof(ev)) ==
	       sizeof(short_ev));
	assert(!memcmp(ev, short_ev, sizeof(short_ev)));
	assert(hes_wcn_bt_uart_event_stream(&io, &rx, ev, sizeof(ev)) ==
	       sizeof(lver));
	assert(!memcmp(ev, lver, sizeof(lver)));
	assert(s.rx_pos == s.rx_len && !rx.used && !rx.poisoned);

	/* Invalid arguments and frame/capacity errors poison the session. */
	hes_wcn_bt_rx_init(&rx);
	assert(!hes_wcn_bt_uart_event_stream(NULL, &rx, ev, sizeof(ev)));
	assert(rx.poisoned);
	hes_wcn_bt_rx_init(&rx);
	assert(!hes_wcn_bt_uart_event_stream(&io, &rx, NULL, sizeof(ev)));
	assert(rx.poisoned);
	hes_wcn_bt_rx_init(&rx);
	assert(!hes_wcn_bt_uart_event_stream(&io, &rx, ev, 2));
	assert(rx.poisoned);
	hes_wcn_bt_rx_init(&rx);
	struct hes_wcn_bt_io no_read = { &s, NULL, NULL, setup_sleep };
	assert(!hes_wcn_bt_uart_event_stream(&no_read, &rx, ev, sizeof(ev)));
	assert(rx.poisoned);

	/* Non-event byte, malformed event code, and too-small destination. */
	static const uint8_t non_event[] = { 1, 0x34, 0x12, 0 };
	setup_queue_event(&s, non_event, sizeof(non_event));
	hes_wcn_bt_rx_init(&rx);
	assert(!hes_wcn_bt_uart_event_stream(&io, &rx, ev, sizeof(ev)));
	assert(rx.poisoned);
	static const uint8_t bad_code[] = { 4, 0, 0 };
	setup_queue_event(&s, bad_code, sizeof(bad_code));
	hes_wcn_bt_rx_init(&rx);
	assert(!hes_wcn_bt_uart_event_stream(&io, &rx, ev, sizeof(ev)));
	assert(rx.poisoned);
	setup_queue_event(&s, late_cc + 5, 8);
	hes_wcn_bt_rx_init(&rx);
	assert(!hes_wcn_bt_uart_event_stream(&io, &rx, ev, 7));
	assert(rx.poisoned);
	s.rx_pos = s.rx_len = 0; /* drop bytes left after the poisoned call */

	/* Truncated event times out with bounded polling and poisons. */
	static const uint8_t truncated[] = { 4, 0x0e, 5, 1, 0, 0xfc, 0 };
	setup_queue_event(&s, truncated, sizeof(truncated));
	hes_wcn_bt_rx_init(&rx);
	sleeps = s.sleeps;
	assert(!hes_wcn_bt_uart_event_stream(&io, &rx, ev, sizeof(ev)));
	assert(rx.poisoned && s.sleeps > sleeps && s.sleeps - sleeps <= 100);

	/* RX IRQ error path also poisons without accepting bytes. */
	setup_queue_event(&s, late_cc + 5, 8);
	hes_wcn_bt_rx_init(&rx);
	s.rx_irq = 2;
	assert(!hes_wcn_bt_uart_event_stream(&io, &rx, ev, sizeof(ev)));
	assert(rx.poisoned);
	s.rx_irq = 0;
}

static void test_bt_stream_sweep(void)
{
	struct fake_setup s = {
		.status = 1U << 12, .m_clk = 0x11, .s_clk = 0x11
	};
	struct hes_wcn_bt_io io = { &s, setup_read, NULL, setup_sleep };
	struct hes_wcn_bt_rx rx;
	uint8_t out[HES_WCN_BT_STREAM_BYTES];
	uint8_t events[3][HES_WCN_BT_STREAM_BYTES];

	/* Every payload length 0..255 with every 1..4-byte FIFO chunk,
	 * three coalesced events per fixture, byte-for-byte verified. */
	for (unsigned payload = 0; payload <= UINT8_MAX; ++payload) {
		const size_t total = 3 + payload;
		for (unsigned chunk = 1; chunk <= 4; ++chunk) {
			s.rx_pos = s.rx_len = 0;
			s.rx_chunk = chunk;
			s.rx_irq = 0;
			for (unsigned e = 0; e < 3; ++e) {
				events[e][0] = 4;
				events[e][1] = (uint8_t)(0x80U + e);
				events[e][2] = (uint8_t)payload;
				for (unsigned i = 0; i < payload; ++i)
					events[e][3 + i] =
						(uint8_t)(payload * 11U + e * 53U + i * 7U + 1U);
				setup_queue_event(&s, events[e], total);
			}
			hes_wcn_bt_rx_init(&rx);
			for (unsigned e = 0; e < 3; ++e) {
				assert(hes_wcn_bt_uart_event_stream(
				           &io, &rx, out, sizeof(out)) == total);
				assert(!memcmp(out, events[e], total));
				assert(!rx.poisoned);
			}
			assert(!rx.used && s.rx_pos == s.rx_len);
		}
	}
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
	1, 123, 2, bdf, sizeof(bdf), 0x12345678, 0x99000000, 4096, NULL
};
static const uint8_t server[52] = {
	1,0,0,0, 4,0,0,0, 7,0,0,0, 0xfe,0xff,0xff,0xff,
	0,0,0,0, 20,0,0,0, 1,0,0,0, 0xfe,0xff,0xff,0xff,
	4,0,0,0, 0x45,0,0,0, 1,2,0,0, 7,0,0,0, 99,0,0,0
};

enum test_grant_mode {
	G_VALID, G_REFUSE, G_BAD_ALIGN, G_BAD_TYPE, G_SMALL, G_BAD_IOVA,
	G_OVERLAP_M3, G_OVERLAP_PREV, G_PARTIAL
};
struct test_owner {
	enum test_grant_mode mode;
	unsigned calls, granted, releases;
};
static bool test_grant(void *ctx, const struct hes_wcn_qmi_mem_req *req,
                       struct hes_wcn_qmi_mem_grant *out)
{
	struct test_owner *o = ctx;
	const unsigned call = o->calls++;
	if (o->mode == G_REFUSE || (o->mode == G_PARTIAL && call != 0))
		return false;
	uint64_t dma = UINT64_C(0x9a000000) + (uint64_t)call * 0x10000U;
	uint64_t size = req->size;
	int32_t type = req->type;
	if (o->mode == G_BAD_ALIGN) dma += 1;
	else if (o->mode == G_BAD_TYPE) type += 1;
	else if (o->mode == G_SMALL) size = req->size ? req->size - 1 : 0;
	else if (o->mode == G_BAD_IOVA) dma = HES_WCN_IPA_IOVA;
	else if (o->mode == G_OVERLAP_M3) dma = UINT64_C(0x99000000);
	else if (o->mode == G_OVERLAP_PREV && call > 0) dma = UINT64_C(0x9a000000);
	out->dma = dma;
	out->size = size;
	out->type = type;
	++o->granted;
	return true;
}
static void test_release(void *ctx, const struct hes_wcn_qmi_mem_grant *grant)
{
	struct test_owner *o = ctx;
	assert(grant && grant->dma && grant->size && grant->type);
	++o->releases;
}

static size_t wire_qmi_ex(uint8_t *dst, size_t cap, uint8_t type, uint16_t txn,
                          uint16_t id, const uint8_t *tlvs, size_t tlvlen,
                          uint32_t src_node, uint32_t src_port,
                          uint32_t dst_node, uint32_t dst_port)
{
	if (!dst || tlvlen > UINT16_MAX - HES_QMI_HEADER_BYTES)
		return 0;
	const size_t payload = HES_QMI_HEADER_BYTES + tlvlen;
	const size_t total = HES_QRTR_HEADER_BYTES + ((payload + 3) & ~(size_t)3);
	if (cap < total)
		return 0;
	memset(dst, 0, total);
	put32(dst, 1); put32(dst + 4, HES_QRTR_DATA);
	put32(dst + 8, src_node); put32(dst + 12, src_port);
	put32(dst + 16, 1); put32(dst + 20, (uint32_t)payload);
	put32(dst + 24, dst_node); put32(dst + 28, dst_port);
	uint8_t *q = dst + HES_QRTR_HEADER_BYTES;
	q[0] = type; put16(q + 1, txn); put16(q + 3, id); put16(q + 5, (uint16_t)tlvlen);
	if (tlvlen)
		memcpy(q + HES_QMI_HEADER_BYTES, tlvs, tlvlen);
	return total;
}
static size_t wire_qmi(uint8_t *dst, size_t cap, uint8_t type, uint16_t txn,
                       uint16_t id, const uint8_t *tlvs, size_t tlvlen)
{
	return wire_qmi_ex(dst, cap, type, txn, id, tlvs, tlvlen, 7, 99, 1, 123);
}
static size_t wire_reply(uint8_t *dst, size_t cap, uint16_t txn, uint16_t id,
                         bool fail, uint16_t error)
{
	uint8_t tlv[32];
	size_t n = 7;
	tlv[0] = 2;
	put16(tlv + 1, 4);
	put16(tlv + 3, fail ? 1 : 0);
	put16(tlv + 5, fail ? error : 0);
	if (!fail && id == HES_WLFW_CAP) {
		tlv[7] = 0x11; put16(tlv + 8, 4); put32(tlv + 10, 0x12345678U);
		n = 14;
	}
	return wire_qmi(dst, cap, HES_QMI_RESPONSE, txn, id, tlv, n);
}
static size_t build_seg(uint8_t *dst, uint32_t size, int32_t type,
                        const struct hes_wcn_qmi_mem_cfg *cfg, unsigned count)
{
	if (!dst || count > HES_WLFW_MAX_MEM_CFG)
		return 0;
	put32(dst, size);
	put32(dst + 4, (uint32_t)type);
	dst[8] = (uint8_t)count;
	size_t at = 9;
	for (unsigned i = 0; i < count; ++i) {
		put64(dst + at, cfg[i].offset);
		put32(dst + at + 8, cfg[i].size);
		dst[at + 12] = cfg[i].secure;
		at += 13;
	}
	return at;
}
static size_t request_mem_tlv(uint8_t *out, size_t cap, const uint8_t *segs,
                              size_t segslen, uint8_t count)
{
	if (!out || cap < 4 || segslen > UINT16_MAX - 1 || cap - 4 < segslen)
		return 0;
	out[0] = 1;
	put16(out + 1, (uint16_t)(1 + segslen));
	out[3] = count;
	if (segslen)
		memcpy(out + 4, segs, segslen);
	return 4 + segslen;
}
static size_t wire_request_mem_ex(uint8_t *dst, size_t cap, const uint8_t *segs,
                                  size_t segslen, uint8_t count,
                                  uint32_t src_node, uint32_t src_port)
{
	uint8_t tlv[2048];
	if (segslen + 4 > sizeof(tlv))
		return 0;
	const size_t tn = request_mem_tlv(tlv, sizeof(tlv), segs, segslen, count);
	if (!tn)
		return 0;
	return wire_qmi_ex(dst, cap, HES_QMI_INDICATION, 0, HES_WLFW_REQUEST_MEM,
	                   tlv, tn, src_node, src_port, 1, 123);
}
static size_t wire_request_mem(uint8_t *dst, size_t cap, const uint8_t *segs,
                               size_t segslen, uint8_t count)
{
	return wire_request_mem_ex(dst, cap, segs, segslen, count, 7, 99);
}
static size_t wire_empty_ind(uint8_t *dst, size_t cap, uint16_t id)
{
	return wire_qmi(dst, cap, HES_QMI_INDICATION, 0, id, NULL, 0);
}
static size_t build_two_mem_segs(uint8_t *segs)
{
	const struct hes_wcn_qmi_mem_cfg cfg[2] = {
		{ 0x100, 0x1000, 0 }, { 0x1100, 0x100, 1 }
	};
	size_t at = build_seg(segs, 0x2000, HES_WLFW_MEM_HOST_DDR, cfg, 2);
	at += build_seg(segs + at, 0x800, HES_WLFW_MEM_CALDB, NULL, 0);
	return at;
}

static void send_req(struct hes_wcn_qmi *q, uint8_t *tx, size_t cap,
                     uint16_t id, size_t expected)
{
	assert(q && q->phase == id && q->txn && !q->waiting &&
	       hes_wcn_qmi_can_request(q));
	const uint16_t txn = q->txn;
	tx[0] = 0xcc;
	assert(!hes_wcn_qmi_request(q, tx, expected - 1) && !q->waiting &&
	       tx[0] == 0xcc && q->phase == id && q->txn == txn);
	const size_t n = hes_wcn_qmi_request(q, tx, cap);
	assert(n == expected && q->waiting && q->txn == txn);
	assert(!hes_wcn_qmi_request(q, tx, cap));
	struct hes_wcn_qmi_msg m;
	assert(hes_wcn_qmi_decode(tx, n, &m));
	assert(m.type == HES_QMI_REQUEST && m.id == id && m.txn == txn);
	assert(m.packet.src_node == q->config.node && m.packet.src_port == q->config.port);
	assert(m.packet.dst_node == q->peer_node && m.packet.dst_port == q->peer_port);
}
static void send_pos(struct hes_wcn_qmi *q, uint8_t *rx, size_t cap, uint16_t id)
{
	const uint16_t txn = q->txn;
	const size_t n = wire_reply(rx, cap, txn, id, false, 0);
	struct hes_wcn_qmi_msg m;
	const bool ok = n && hes_wcn_qmi_decode(rx, n, &m) && m.type == HES_QMI_RESPONSE &&
	                m.id == id && m.txn == txn && !m.result && !m.error;
	if (!ok)
		fprintf(stderr, "send_pos fail id=%u txn=%u n=%zu dec=%d m.type=%u m.id=%u m.txn=%u res=%u err=%u\n",
		        id, txn, n, hes_wcn_qmi_decode(rx, n, &m), m.type, m.id, m.txn, m.result, m.error);
	assert(ok);
	assert(hes_wcn_qmi_response(q, rx, n));
	assert(!hes_wcn_qmi_response(q, rx, n));
}
static void send_neg(struct hes_wcn_qmi *q, uint8_t *rx, size_t cap,
                     uint16_t id, uint16_t error)
{
	const uint16_t txn = q->txn;
	const size_t n = wire_reply(rx, cap, txn, id, true, error);
	assert(n && hes_wcn_qmi_response(q, rx, n));
	assert(q->phase == HES_WLFW_FAILED && q->error == error && !q->waiting);
	assert(!hes_wcn_qmi_response(q, rx, n));
}
static void prepare_wait_request(struct hes_wcn_qmi *q,
                                 const struct hes_wcn_qmi_config *cfg,
                                 uint8_t *tx, size_t txc, uint8_t *rx, size_t rxc,
                                 uint16_t first_txn)
{
	assert(hes_wcn_qmi_fresh(q));
	assert(hes_wcn_qmi_init(q, cfg, server, sizeof(server), first_txn));
	send_req(q, tx, txc, HES_WLFW_IND_REGISTER, 68);
	send_pos(q, rx, rxc, HES_WLFW_IND_REGISTER);
	assert(q->phase == HES_WLFW_HOST_CAP && !q->waiting);
	send_req(q, tx, txc, HES_WLFW_HOST_CAP, 68);
	send_pos(q, rx, rxc, HES_WLFW_HOST_CAP);
	assert(q->phase == HES_WLFW_WAIT_REQUEST_MEM && !q->waiting &&
	       hes_wcn_qmi_awaiting_indication(q));
}

static void test_qmi_init_validation(void)
{
	struct hes_wcn_qmi q = {0};
	uint8_t copy[52];
	assert(!hes_wcn_qmi_fresh(NULL) && hes_wcn_qmi_fresh(&q));
	assert(!hes_wcn_qmi_init(NULL, &client, server, sizeof(server), 1));
	assert(!hes_wcn_qmi_init(&q, NULL, server, sizeof(server), 1));
	assert(!hes_wcn_qmi_init(&q, &client, NULL, sizeof(server), 1));
	assert(!hes_wcn_qmi_init(&q, &client, server, sizeof(server), 0));
	for (size_t n = 0; n < sizeof(server); ++n)
		assert(!hes_wcn_qmi_init(&q, &client, server, n, 1));
	const size_t corrupt[] = {4, 12, 32, 36, 40, 41, 44, 48};
	for (size_t i = 0; i < COUNT(corrupt); ++i) {
		memcpy(copy, server, sizeof(copy));
		copy[corrupt[i]] = 0;
		assert(!hes_wcn_qmi_init(&q, &client, copy, sizeof(copy), 1));
	}
	struct hes_wcn_qmi_config bad = client;
	bad.port = HES_QRTR_CTRL_PORT;
	assert(!hes_wcn_qmi_init(&q, &bad, server, sizeof(server), 1));
	bad = client; bad.instance |= 1U << 24;
	assert(!hes_wcn_qmi_init(&q, &bad, server, sizeof(server), 1));
	bad = client; bad.bdf = NULL;
	assert(!hes_wcn_qmi_init(&q, &bad, server, sizeof(server), 1));
	bad = client; bad.bdf_size = 0;
	assert(!hes_wcn_qmi_init(&q, &bad, server, sizeof(server), 1));
#if SIZE_MAX > UINT32_MAX
	bad.bdf_size = SIZE_MAX;
	assert(!hes_wcn_qmi_init(&q, &bad, server, sizeof(server), 1));
#endif
	bad = client; bad.m3_dma++;
	assert(!hes_wcn_qmi_init(&q, &bad, server, sizeof(server), 1));
	bad.m3_dma = HES_WCN_IPA_IOVA - 4096; bad.m3_size = 4097;
	assert(!hes_wcn_qmi_init(&q, &bad, server, sizeof(server), 1));
	assert(hes_wcn_qmi_fresh(&q));
	struct hes_wcn_qmi_msg m;
	uint8_t tx[128];
	assert(!hes_wcn_qmi_request(NULL, tx, sizeof(tx)) &&
	       !hes_wcn_qmi_request(&q, NULL, sizeof(tx)));
	assert(!hes_wcn_qmi_decode(NULL, 48, &m) &&
	       !hes_wcn_qmi_decode(server, sizeof(server), &m));
}

static void test_qmi_flow(void)
{
	static uint8_t tx[6400];
	uint8_t rx[200], ind[256], segs[64];
	struct hes_wcn_qmi q = {0};
	struct hes_wcn_qmi_msg m;
	struct test_owner owner = { 0 };
	const struct hes_wcn_qmi_mem_owner mo = { &owner, test_grant, test_release };
	struct hes_wcn_qmi_config cfg = client;
	cfg.mem_owner = &mo;
	const size_t seglen = build_two_mem_segs(segs);
	size_t n = wire_request_mem(ind, sizeof(ind), segs, seglen, 2);
	assert(n);
	assert(hes_wcn_qmi_init(&q, &cfg, server, sizeof(server), UINT16_MAX));
	assert(q.peer_port == 99 && q.peer_node == 7 && !q.waiting);
	send_req(&q, tx, sizeof(tx), HES_WLFW_IND_REGISTER, 68);
	send_pos(&q, rx, sizeof(rx), HES_WLFW_IND_REGISTER);
	assert(q.phase == HES_WLFW_HOST_CAP && q.txn == 1);
	send_req(&q, tx, sizeof(tx), HES_WLFW_HOST_CAP, 68);
	send_pos(&q, rx, sizeof(rx), HES_WLFW_HOST_CAP);
	assert(q.phase == HES_WLFW_WAIT_REQUEST_MEM);
	assert(!hes_wcn_qmi_can_request(&q) && hes_wcn_qmi_awaiting_indication(&q));
	assert(!hes_wcn_qmi_request(&q, tx, sizeof(tx)));
	assert(hes_wcn_qmi_indication(&q, ind, n));
	assert(q.phase == HES_WLFW_RESPOND_MEM && q.mem_requested &&
	       !q.mem_acknowledged && q.mem_count == 2);
	assert(owner.calls == 2 && owner.granted == 2 && owner.releases == 0);
	assert(hes_wcn_qmi_can_request(&q) && !hes_wcn_qmi_awaiting_indication(&q));
	send_req(&q, tx, sizeof(tx), HES_WLFW_RESPOND_MEM, 80);
	uint8_t *fields = tx + HES_QRTR_HEADER_BYTES + HES_QMI_HEADER_BYTES;
	assert(fields[0] == 1 && get16(fields + 1) == 35 && fields[3] == 2);
	assert(get64(fields + 4) == UINT64_C(0x9a000000) &&
	       get32(fields + 12) == 0x2000 &&
	       get32(fields + 16) == HES_WLFW_MEM_HOST_DDR && fields[20] == 0);
	assert(get64(fields + 21) == UINT64_C(0x9a010000) &&
	       get32(fields + 29) == 0x800 &&
	       get32(fields + 33) == HES_WLFW_MEM_CALDB && fields[37] == 0);
	send_pos(&q, rx, sizeof(rx), HES_WLFW_RESPOND_MEM);
	assert(q.phase == HES_WLFW_WAIT_FW_MEM_READY && q.mem_acknowledged);
	assert(!hes_wcn_qmi_can_request(&q) && hes_wcn_qmi_awaiting_indication(&q));
	n = wire_empty_ind(ind, sizeof(ind), HES_WLFW_FW_MEM_READY);
	assert(n && hes_wcn_qmi_indication(&q, ind, n));
	assert(q.phase == HES_WLFW_CAP && q.fw_mem_ready);
	send_req(&q, tx, sizeof(tx), HES_WLFW_CAP, 40);
	send_pos(&q, rx, sizeof(rx), HES_WLFW_CAP);
	assert(q.phase == HES_WLFW_BDF_DOWNLOAD && q.has_board &&
	       q.board_id == client.file_id && q.acknowledged == 0);
	send_req(&q, tx, sizeof(tx), HES_WLFW_BDF_DOWNLOAD, 6224);
	fields = tx + HES_QRTR_HEADER_BYTES + HES_QMI_HEADER_BYTES;
	assert(get32(fields + 7) == client.file_id &&
	       get32(fields + 14) == sizeof(bdf) &&
	       get32(fields + 21) == 0 && get16(fields + 28) == HES_WLFW_BDF_BYTES);
	assert(!memcmp(fields + 30, bdf, HES_WLFW_BDF_BYTES));
	assert(fields[33 + HES_WLFW_BDF_BYTES] == 0);
	fields[33 + HES_WLFW_BDF_BYTES] = 1;
	assert(!hes_wcn_qmi_decode(tx, 6224, &m));
	fields[33 + HES_WLFW_BDF_BYTES] = 0;
	send_pos(&q, rx, sizeof(rx), HES_WLFW_BDF_DOWNLOAD);
	assert(q.phase == HES_WLFW_BDF_DOWNLOAD && q.acknowledged == HES_WLFW_BDF_BYTES);
	send_req(&q, tx, sizeof(tx), HES_WLFW_BDF_DOWNLOAD, 80);
	fields = tx + HES_QRTR_HEADER_BYTES + HES_QMI_HEADER_BYTES;
	assert(get32(fields + 21) == 1 && get16(fields + 28) == 1);
	assert(!memcmp(fields + 30, bdf + HES_WLFW_BDF_BYTES, 1));
	assert(fields[33 + 1] == 1);
	send_pos(&q, rx, sizeof(rx), HES_WLFW_BDF_DOWNLOAD);
	assert(q.phase == HES_WLFW_M3_INFO && q.acknowledged == sizeof(bdf));
	send_req(&q, tx, sizeof(tx), HES_WLFW_M3_INFO, 60);
	fields = tx + HES_QRTR_HEADER_BYTES + HES_QMI_HEADER_BYTES;
	assert(get64(fields + 3) == client.m3_dma && get32(fields + 14) == client.m3_size);
	fields[3] |= 1;
	assert(!hes_wcn_qmi_decode(tx, 60, &m));
	fields[3] &= (uint8_t)~1U;
	send_pos(&q, rx, sizeof(rx), HES_WLFW_M3_INFO);
	assert(q.phase == HES_WLFW_WAIT_FW_READY);
	n = wire_empty_ind(ind, sizeof(ind), HES_WLFW_FW_READY);
	assert(n && hes_wcn_qmi_indication(&q, ind, n));
	assert(q.phase == HES_WLFW_WLAN_INI && q.fw_ready);
	send_req(&q, tx, sizeof(tx), HES_WLFW_WLAN_INI, 44);
	fields = tx + HES_QRTR_HEADER_BYTES + HES_QMI_HEADER_BYTES;
	assert(fields[0] == 0x10 && fields[3] == 1);
	send_pos(&q, rx, sizeof(rx), HES_WLFW_WLAN_INI);
	send_req(&q, tx, sizeof(tx), HES_WLFW_WLAN_CFG, 52);
	fields = tx + HES_QRTR_HEADER_BYTES + HES_QMI_HEADER_BYTES;
	assert(fields[0] == 0x10 && get16(fields + 1) == 7 &&
	       !memcmp(fields + 3, "HES-W00", 7));
	send_pos(&q, rx, sizeof(rx), HES_WLFW_WLAN_CFG);
	send_req(&q, tx, sizeof(tx), HES_WLFW_WLAN_MODE, 48);
	fields = tx + HES_QRTR_HEADER_BYTES + HES_QMI_HEADER_BYTES;
	assert(fields[0] == 1 && fields[3] == 0 && fields[4] == 0 &&
	       fields[5] == 0 && fields[6] == 0);
	send_pos(&q, rx, sizeof(rx), HES_WLFW_WLAN_MODE);
	assert(q.phase == HES_WLFW_DONE && q.fw_ready && q.fw_mem_ready &&
	       q.mem_acknowledged && q.acknowledged == sizeof(bdf));
	assert(!hes_wcn_qmi_can_request(&q) && !hes_wcn_qmi_awaiting_indication(&q));
	assert(!hes_wcn_qmi_request(&q, tx, sizeof(tx)));
	n = wire_empty_ind(ind, sizeof(ind), HES_WLFW_FW_READY);
	assert(n && !hes_wcn_qmi_indication(&q, ind, n));
	assert(!hes_wcn_qmi_retire_memory(&q, false) && owner.releases == 0);
	assert(hes_wcn_qmi_retire_memory(&q, true) && owner.releases == 2);
	assert(q.mem_count == 0 && !q.mem_requested && !q.mem_acknowledged);
	assert(q.phase == HES_WLFW_UNINIT && !q.fw_ready && !q.fw_mem_ready &&
	       !q.waiting && q.txn == 0 && hes_wcn_qmi_fresh(&q));
	assert(!hes_wcn_qmi_can_request(&q) && !hes_wcn_qmi_awaiting_indication(&q));
	assert(!hes_wcn_qmi_request(&q, tx, sizeof(tx)));
	n = wire_empty_ind(ind, sizeof(ind), HES_WLFW_FW_READY);
	assert(n && !hes_wcn_qmi_indication(&q, ind, n));
	n = wire_reply(rx, sizeof(rx), 1, HES_WLFW_IND_REGISTER, false, 0);
	assert(n && !hes_wcn_qmi_response(&q, rx, n));
	assert(hes_wcn_qmi_retire_memory(&q, true) && owner.releases == 2);
	/* Intentional fresh setup after retire is allowed and zeroes old state. */
	assert(hes_wcn_qmi_init(&q, &cfg, server, sizeof(server), 3));
	assert(!hes_wcn_qmi_fresh(&q) && q.phase == HES_WLFW_IND_REGISTER &&
	       q.txn == 3 && q.mem_count == 0 && !q.fw_ready);
	assert(!hes_wcn_qmi_init(&q, &cfg, server, sizeof(server), 3));
	assert(q.phase == HES_WLFW_IND_REGISTER && q.txn == 3);
	assert(hes_wcn_qmi_retire_memory(&q, true) && owner.releases == 2);
	assert(hes_wcn_qmi_fresh(&q));
}

static void test_qmi_malformed(void)
{
	static uint8_t packet[4096], many[53 * 9], raw[2048];
	struct hes_wcn_qmi_msg m;
	uint8_t seg[35];
	const size_t seglen = build_seg(seg, 0x1000, HES_WLFW_MEM_HOST_DDR, NULL, 0);
	assert(seglen == 9);
	size_t n = wire_request_mem(packet, sizeof(packet), seg, seglen, 1);
	assert(n && hes_wcn_qmi_decode(packet, n, &m) && m.mem_count == 1);
	struct hes_wcn_qmi_mem_iter it;
	struct hes_wcn_qmi_mem_req req;
	assert(!hes_wcn_qmi_mem_begin(NULL, &it) && !hes_wcn_qmi_mem_begin(&m, NULL));
	assert(hes_wcn_qmi_mem_begin(&m, &it));
	assert(!hes_wcn_qmi_mem_next(&it, NULL) && !hes_wcn_qmi_mem_next(NULL, &req));
	assert(hes_wcn_qmi_mem_next(&it, &req) && req.size == 0x1000 &&
	       req.type == HES_WLFW_MEM_HOST_DDR && req.cfg_count == 0);
	assert(!hes_wcn_qmi_mem_next(&it, &req));
	for (size_t j = 0; j < n; ++j)
		assert(!hes_wcn_qmi_decode(packet, j, &m));

	n = wire_request_mem(packet, sizeof(packet), seg, seglen, 0);
	assert(n && !hes_wcn_qmi_decode(packet, n, &m));
	n = wire_request_mem(packet, sizeof(packet), seg, seglen, 53);
	assert(n && !hes_wcn_qmi_decode(packet, n, &m));
	uint8_t extra[10]; memcpy(extra, seg, 9); extra[9] = 0;
	n = wire_request_mem(packet, sizeof(packet), extra, sizeof(extra), 1);
	assert(n && !hes_wcn_qmi_decode(packet, n, &m));
	seg[8] = 3;
	n = wire_request_mem(packet, sizeof(packet), seg, 9, 1);
	assert(n && !hes_wcn_qmi_decode(packet, n, &m));
	seg[8] = 2;
	n = wire_request_mem(packet, sizeof(packet), seg, 9, 1);
	assert(n && !hes_wcn_qmi_decode(packet, n, &m));
	build_seg(seg, 0, HES_WLFW_MEM_HOST_DDR, NULL, 0);
	n = wire_request_mem(packet, sizeof(packet), seg, 9, 1);
	assert(n && !hes_wcn_qmi_decode(packet, n, &m));
	struct hes_wcn_qmi_mem_cfg cfg = { 0, 0x1000, 2 };
	size_t badlen = build_seg(seg, 0x1000, HES_WLFW_MEM_HOST_DDR, &cfg, 1);
	n = wire_request_mem(packet, sizeof(packet), seg, badlen, 1);
	assert(n && !hes_wcn_qmi_decode(packet, n, &m));
	cfg = (struct hes_wcn_qmi_mem_cfg){ UINT64_MAX - 3, 8, 0 };
	badlen = build_seg(seg, 0x1000, HES_WLFW_MEM_HOST_DDR, &cfg, 1);
	n = wire_request_mem(packet, sizeof(packet), seg, badlen, 1);
	assert(n && !hes_wcn_qmi_decode(packet, n, &m));
	cfg = (struct hes_wcn_qmi_mem_cfg){ 0x800, 0x1000, 0 };
	badlen = build_seg(seg, 0x1000, HES_WLFW_MEM_HOST_DDR, &cfg, 1);
	n = wire_request_mem(packet, sizeof(packet), seg, badlen, 1);
	assert(n && !hes_wcn_qmi_decode(packet, n, &m));
	build_seg(seg, 0x1000, HES_WLFW_MEM_HOST_DDR, NULL, 0);
	uint8_t one[32];
	one[0] = 1; put16(one + 1, 10); one[3] = 1; memcpy(one + 4, seg, 9);
	assert(13 + 13 <= sizeof(raw));
	memcpy(raw, one, 13); memcpy(raw + 13, one, 13);
	n = wire_qmi(packet, sizeof(packet), HES_QMI_INDICATION, 0,
	             HES_WLFW_REQUEST_MEM, raw, 26);
	assert(n && !hes_wcn_qmi_decode(packet, n, &m));

	for (unsigned i = 0; i < 52; ++i)
		assert(build_seg(many + i * 9, 0x1000, HES_WLFW_MEM_HOST_DDR, NULL, 0) == 9);
	assert(build_seg(many + 52 * 9, 0x1000, HES_WLFW_MEM_HOST_DDR, NULL, 0) == 9);
	n = wire_request_mem(packet, sizeof(packet), many, 52 * 9, 52);
	assert(n && hes_wcn_qmi_decode(packet, n, &m) && m.mem_count == 52);
	assert(hes_wcn_qmi_mem_begin(&m, &it));
	for (unsigned i = 0; i < 52; ++i)
		assert(hes_wcn_qmi_mem_next(&it, &req));
	assert(!hes_wcn_qmi_mem_next(&it, &req));
	n = wire_request_mem(packet, sizeof(packet), many, 53 * 9, 52);
	assert(n && !hes_wcn_qmi_decode(packet, n, &m));
	n = wire_request_mem(packet, sizeof(packet), many, 53 * 9, 53);
	assert(n && !hes_wcn_qmi_decode(packet, n, &m));

	n = wire_empty_ind(packet, sizeof(packet), HES_WLFW_FW_MEM_READY);
	assert(n && hes_wcn_qmi_decode(packet, n, &m) && m.mem_count == 0);
	n = wire_empty_ind(packet, sizeof(packet), HES_WLFW_FW_READY);
	assert(n && hes_wcn_qmi_decode(packet, n, &m));
	raw[0] = 1; put16(raw + 1, 1); raw[3] = 0;
	n = wire_qmi(packet, sizeof(packet), HES_QMI_INDICATION, 0,
	             HES_WLFW_FW_READY, raw, 4);
	assert(n && !hes_wcn_qmi_decode(packet, n, &m));
	n = wire_qmi(packet, sizeof(packet), HES_QMI_INDICATION, 1,
	             HES_WLFW_FW_READY, NULL, 0);
	assert(n && !hes_wcn_qmi_decode(packet, n, &m));
	n = wire_qmi(packet, sizeof(packet), HES_QMI_INDICATION, 0,
	             HES_WLFW_RESPOND_MEM, NULL, 0);
	assert(n && !hes_wcn_qmi_decode(packet, n, &m));
	n = wire_qmi(packet, sizeof(packet), HES_QMI_INDICATION, 0, 0x21, NULL, 0);
	assert(n && !hes_wcn_qmi_decode(packet, n, &m));

	raw[0] = 2; put16(raw + 1, 4); put16(raw + 3, 0); put16(raw + 5, 0);
	n = wire_qmi(packet, sizeof(packet), HES_QMI_RESPONSE, 0,
	             HES_WLFW_IND_REGISTER, raw, 7);
	assert(n && !hes_wcn_qmi_decode(packet, n, &m));
	n = wire_qmi(packet, sizeof(packet), HES_QMI_RESPONSE, 1,
	             HES_WLFW_IND_REGISTER, raw, 7);
	assert(n && hes_wcn_qmi_decode(packet, n, &m) && !m.result && !m.error);
	put16(raw + 3, 2);
	n = wire_qmi(packet, sizeof(packet), HES_QMI_RESPONSE, 1,
	             HES_WLFW_IND_REGISTER, raw, 7);
	assert(n && !hes_wcn_qmi_decode(packet, n, &m));
	put16(raw + 3, 0); put16(raw + 5, 42);
	n = wire_qmi(packet, sizeof(packet), HES_QMI_RESPONSE, 1,
	             HES_WLFW_IND_REGISTER, raw, 7);
	assert(n && !hes_wcn_qmi_decode(packet, n, &m));
	put16(raw + 3, 1); put16(raw + 5, 0);
	n = wire_qmi(packet, sizeof(packet), HES_QMI_RESPONSE, 1,
	             HES_WLFW_IND_REGISTER, raw, 7);
	assert(n && !hes_wcn_qmi_decode(packet, n, &m));
	put16(raw + 3, 0); put16(raw + 5, 0);
	n = wire_qmi(packet, sizeof(packet), HES_QMI_RESPONSE, 1,
	             HES_WLFW_IND_REGISTER, raw, 0);
	assert(n && !hes_wcn_qmi_decode(packet, n, &m));
	memcpy(raw + 7, raw, 7);
	n = wire_qmi(packet, sizeof(packet), HES_QMI_RESPONSE, 1,
	             HES_WLFW_IND_REGISTER, raw, 14);
	assert(n && !hes_wcn_qmi_decode(packet, n, &m));
	raw[7] = 0x10; put16(raw + 8, 8); memset(raw + 10, 0, 8);
	n = wire_qmi(packet, sizeof(packet), HES_QMI_RESPONSE, 1,
	             HES_WLFW_IND_REGISTER, raw, 18);
	assert(n && hes_wcn_qmi_decode(packet, n, &m) && !m.result);
	put16(raw + 8, 4);
	n = wire_qmi(packet, sizeof(packet), HES_QMI_RESPONSE, 1,
	             HES_WLFW_IND_REGISTER, raw, 14);
	assert(n && !hes_wcn_qmi_decode(packet, n, &m));
	raw[7] = 0x10; put16(raw + 8, 1); raw[10] = 0;
	n = wire_qmi(packet, sizeof(packet), HES_QMI_RESPONSE, 1,
	             HES_WLFW_HOST_CAP, raw, 11);
	assert(n && !hes_wcn_qmi_decode(packet, n, &m));
}

static void test_qmi_state_and_owner(void)
{
	static uint8_t tx[6400];
	uint8_t rx[256], ind[256], bad[256], segs[64], seg[35];
	struct hes_wcn_qmi q = {0};
	struct hes_wcn_qmi_config cfg = client;
	cfg.bdf_size = 17;
	struct test_owner owner = { 0 };
	const struct hes_wcn_qmi_mem_owner mo = { &owner, test_grant, test_release };
	cfg.mem_owner = &mo;
	const size_t seglen = build_seg(seg, 0x1000, HES_WLFW_MEM_HOST_DDR, NULL, 0);
	size_t n = wire_request_mem(ind, sizeof(ind), seg, seglen, 1);
	assert(n);
	prepare_wait_request(&q, &cfg, tx, sizeof(tx), rx, sizeof(rx), 1);
	assert(!hes_wcn_qmi_indication(&q, bad, 0));
	n = wire_request_mem_ex(bad, sizeof(bad), seg, seglen, 1, 8, 99);
	assert(n && !hes_wcn_qmi_indication(&q, bad, n));
	n = wire_request_mem_ex(bad, sizeof(bad), seg, seglen, 1, 7, 100);
	assert(n && !hes_wcn_qmi_indication(&q, bad, n));
	n = wire_request_mem(ind, sizeof(ind), seg, seglen, 1);
	memcpy(bad, ind, n); put32(bad + 28, 124);
	assert(!hes_wcn_qmi_indication(&q, bad, n));
	assert(!hes_wcn_qmi_indication(&q, ind, n - 1));
	uint8_t tlv[32];
	const size_t tn = request_mem_tlv(tlv, sizeof(tlv), seg, seglen, 1);
	n = wire_qmi_ex(bad, sizeof(bad), HES_QMI_INDICATION, 1, HES_WLFW_REQUEST_MEM,
	                tlv, tn, 7, 99, 1, 123);
	assert(n && !hes_wcn_qmi_indication(&q, bad, n));
	n = wire_empty_ind(bad, sizeof(bad), HES_WLFW_FW_MEM_READY);
	assert(n && !hes_wcn_qmi_indication(&q, bad, n));
	n = wire_empty_ind(bad, sizeof(bad), HES_WLFW_FW_READY);
	assert(n && !hes_wcn_qmi_indication(&q, bad, n));
	assert(q.phase == HES_WLFW_WAIT_REQUEST_MEM && owner.calls == 0);
	n = wire_request_mem(ind, sizeof(ind), seg, seglen, 1);
	assert(n && hes_wcn_qmi_indication(&q, ind, n));
	assert(q.phase == HES_WLFW_RESPOND_MEM && owner.calls == 1 &&
	       owner.granted == 1 && q.mem_count == 1);
	assert(!hes_wcn_qmi_indication(&q, ind, n) && owner.calls == 1);
	send_req(&q, tx, sizeof(tx), HES_WLFW_RESPOND_MEM, 60);
	send_pos(&q, rx, sizeof(rx), HES_WLFW_RESPOND_MEM);
	assert(q.phase == HES_WLFW_WAIT_FW_MEM_READY);
	assert(!hes_wcn_qmi_indication(&q, ind, n));
	n = wire_empty_ind(ind, sizeof(ind), HES_WLFW_FW_READY);
	assert(n && !hes_wcn_qmi_indication(&q, ind, n));
	n = wire_qmi_ex(bad, sizeof(bad), HES_QMI_INDICATION, 0, HES_WLFW_FW_MEM_READY,
	                NULL, 0, 8, 99, 1, 123);
	assert(n && !hes_wcn_qmi_indication(&q, bad, n));
	n = wire_qmi_ex(bad, sizeof(bad), HES_QMI_INDICATION, 1, HES_WLFW_FW_MEM_READY,
	                NULL, 0, 7, 99, 1, 123);
	assert(n && !hes_wcn_qmi_indication(&q, bad, n));
	n = wire_empty_ind(ind, sizeof(ind), HES_WLFW_FW_MEM_READY);
	assert(n && hes_wcn_qmi_indication(&q, ind, n));
	assert(q.phase == HES_WLFW_CAP && q.fw_mem_ready);
	assert(!hes_wcn_qmi_indication(&q, ind, n));
	n = wire_empty_ind(ind, sizeof(ind), HES_WLFW_FW_READY);
	assert(n && !hes_wcn_qmi_indication(&q, ind, n));
	send_req(&q, tx, sizeof(tx), HES_WLFW_CAP, 40);
	send_pos(&q, rx, sizeof(rx), HES_WLFW_CAP);
	assert(q.phase == HES_WLFW_BDF_DOWNLOAD);
	assert(!hes_wcn_qmi_indication(&q, ind, n));
	send_req(&q, tx, sizeof(tx), HES_WLFW_BDF_DOWNLOAD, 96);
	send_pos(&q, rx, sizeof(rx), HES_WLFW_BDF_DOWNLOAD);
	assert(q.phase == HES_WLFW_M3_INFO && q.acknowledged == 17);
	send_req(&q, tx, sizeof(tx), HES_WLFW_M3_INFO, 60);
	n = wire_empty_ind(ind, sizeof(ind), HES_WLFW_FW_READY);
	assert(n && !hes_wcn_qmi_indication(&q, ind, n));
	assert(q.phase == HES_WLFW_M3_INFO && q.waiting);
	send_pos(&q, rx, sizeof(rx), HES_WLFW_M3_INFO);
	assert(q.phase == HES_WLFW_WAIT_FW_READY);
	n = wire_empty_ind(ind, sizeof(ind), HES_WLFW_FW_MEM_READY);
	assert(n && !hes_wcn_qmi_indication(&q, ind, n));
	n = wire_qmi_ex(bad, sizeof(bad), HES_QMI_INDICATION, 0, HES_WLFW_FW_READY,
	                NULL, 0, 8, 99, 1, 123);
	assert(n && !hes_wcn_qmi_indication(&q, bad, n));
	n = wire_empty_ind(ind, sizeof(ind), HES_WLFW_FW_READY);
	assert(n && hes_wcn_qmi_indication(&q, ind, n));
	assert(q.phase == HES_WLFW_WLAN_INI && q.fw_ready);
	assert(!hes_wcn_qmi_indication(&q, ind, n));
	assert(hes_wcn_qmi_retire_memory(&q, true) && owner.releases == 1);
	assert(q.phase == HES_WLFW_UNINIT && !q.fw_ready && !q.fw_mem_ready &&
	       !q.waiting && q.txn == 0 && hes_wcn_qmi_fresh(&q));

	/* Memory policy: unsupported regions fail closed before grant(); all
	 * supported types are accepted with an exact-type host reservation. */
	const int32_t unsupported[] = { 0, 2, 5, -1, INT32_MAX };
	for (size_t i = 0; i < COUNT(unsupported); ++i) {
		struct test_owner o = { 0 };
		const struct hes_wcn_qmi_mem_owner m = { &o, test_grant, test_release };
		struct hes_wcn_qmi_config c = cfg; c.mem_owner = &m;
		prepare_wait_request(&q, &c, tx, sizeof(tx), rx, sizeof(rx), 1);
		build_seg(seg, 0x1000, unsupported[i], NULL, 0);
		n = wire_request_mem(ind, sizeof(ind), seg, 9, 1);
		assert(n && !hes_wcn_qmi_indication(&q, ind, n));
		assert(q.phase == HES_WLFW_FAILED && q.error == HES_WLFW_ERROR_LOCAL);
		assert(o.calls == 0 && o.granted == 0 && o.releases == 0 && q.mem_count == 0);
		assert(hes_wcn_qmi_retire_memory(&q, true) && hes_wcn_qmi_fresh(&q));
	}
	const int32_t supported[] = { 1, 3, 4, 9 };
	for (size_t i = 0; i < COUNT(supported); ++i) {
		struct test_owner o = { 0 };
		const struct hes_wcn_qmi_mem_owner m = { &o, test_grant, test_release };
		struct hes_wcn_qmi_config c = cfg; c.mem_owner = &m;
		prepare_wait_request(&q, &c, tx, sizeof(tx), rx, sizeof(rx), 1);
		build_seg(seg, 0x1000, supported[i], NULL, 0);
		n = wire_request_mem(ind, sizeof(ind), seg, 9, 1);
		assert(n && hes_wcn_qmi_indication(&q, ind, n));
		assert(q.phase == HES_WLFW_RESPOND_MEM && o.calls == 1 &&
		       o.granted == 1 && q.mem_count == 1);
		assert(hes_wcn_qmi_retire_memory(&q, true) && o.releases == 1);
		assert(hes_wcn_qmi_fresh(&q) && q.phase == HES_WLFW_UNINIT);
	}
	for (int32_t t = 0; t <= 10; ++t) {
		const bool ok = t == 1 || t == 3 || t == 4 || t == 9;
		assert(hes_wcn_qmi_mem_type_supported(t) == ok);
	}
	assert(!hes_wcn_qmi_mem_type_supported(-1) &&
	       !hes_wcn_qmi_mem_type_supported(INT32_MAX));

	/* Every rejected grant geometry remains owned until quiesced retire. */
	for (unsigned mode = G_BAD_ALIGN; mode <= G_OVERLAP_M3; ++mode) {
		struct test_owner o = { .mode = (enum test_grant_mode)mode };
		const struct hes_wcn_qmi_mem_owner m = { &o, test_grant, test_release };
		struct hes_wcn_qmi_config c = cfg; c.mem_owner = &m;
		prepare_wait_request(&q, &c, tx, sizeof(tx), rx, sizeof(rx), 1);
		build_seg(seg, 0x1000, HES_WLFW_MEM_HOST_DDR, NULL, 0);
		n = wire_request_mem(ind, sizeof(ind), seg, 9, 1);
		assert(n && !hes_wcn_qmi_indication(&q, ind, n));
		assert(q.phase == HES_WLFW_FAILED && q.error == HES_WLFW_ERROR_LOCAL);
		assert(o.calls == 1 && o.granted == 1 && o.releases == 0 &&
		       q.mem_count == 1);
		assert(!hes_wcn_qmi_retire_memory(&q, false) && o.releases == 0);
		assert(hes_wcn_qmi_retire_memory(&q, true) && o.releases == 1);
		assert(hes_wcn_qmi_fresh(&q) && q.phase == HES_WLFW_UNINIT);
	}
	for (unsigned mode = G_OVERLAP_PREV; mode <= G_PARTIAL; ++mode) {
		struct test_owner o = { .mode = (enum test_grant_mode)mode };
		const struct hes_wcn_qmi_mem_owner m = { &o, test_grant, test_release };
		struct hes_wcn_qmi_config c = cfg; c.mem_owner = &m;
		prepare_wait_request(&q, &c, tx, sizeof(tx), rx, sizeof(rx), 1);
		const size_t sl = build_two_mem_segs(segs);
		n = wire_request_mem(ind, sizeof(ind), segs, sl, 2);
		assert(n && !hes_wcn_qmi_indication(&q, ind, n));
		assert(q.phase == HES_WLFW_FAILED && q.error == HES_WLFW_ERROR_LOCAL);
		const unsigned expected = mode == G_PARTIAL ? 1 : 2;
		assert(o.calls == 2 && o.granted == expected && o.releases == 0 &&
		       q.mem_count == expected);
		assert(!hes_wcn_qmi_retire_memory(&q, false) && o.releases == 0);
		assert(hes_wcn_qmi_retire_memory(&q, true) && o.releases == expected);
		assert(hes_wcn_qmi_fresh(&q) && q.phase == HES_WLFW_UNINIT);
	}
	{
		struct test_owner o = { .mode = G_REFUSE };
		const struct hes_wcn_qmi_mem_owner m = { &o, test_grant, test_release };
		struct hes_wcn_qmi_config c = cfg; c.mem_owner = &m;
		prepare_wait_request(&q, &c, tx, sizeof(tx), rx, sizeof(rx), 1);
		n = wire_request_mem(ind, sizeof(ind), seg, 9, 1);
		assert(n && !hes_wcn_qmi_indication(&q, ind, n));
		assert(q.phase == HES_WLFW_FAILED && o.calls == 1 &&
		       o.granted == 0 && o.releases == 0 && q.mem_count == 0);
		assert(hes_wcn_qmi_retire_memory(&q, true) && o.releases == 0);
		assert(hes_wcn_qmi_fresh(&q));
	}
	{
		struct test_owner o = { .mode = G_VALID };
		const struct hes_wcn_qmi_mem_owner m = { &o, test_grant, test_release };
		struct hes_wcn_qmi_config c = cfg; c.mem_owner = &m;
		prepare_wait_request(&q, &c, tx, sizeof(tx), rx, sizeof(rx), 1);
		n = wire_request_mem(ind, sizeof(ind), seg, 9, 1);
		assert(n && hes_wcn_qmi_indication(&q, ind, n));
		send_req(&q, tx, sizeof(tx), HES_WLFW_RESPOND_MEM, 60);
		send_neg(&q, rx, sizeof(rx), HES_WLFW_RESPOND_MEM, 42);
		assert(o.calls == 1 && o.granted == 1 && o.releases == 0 &&
		       q.mem_count == 1 && !q.mem_acknowledged);
		assert(!hes_wcn_qmi_retire_memory(&q, false) && o.releases == 0);
		assert(hes_wcn_qmi_retire_memory(&q, true) && o.releases == 1);
		assert(hes_wcn_qmi_fresh(&q) && q.phase == HES_WLFW_UNINIT);
	}
}

static void test_qmi_lifecycle(void)
{
	struct hes_wcn_qmi q = {0};
	struct test_owner owner = { 0 };
	const struct hes_wcn_qmi_mem_owner mo = { &owner, test_grant, test_release };
	struct hes_wcn_qmi_config cfg = client;
	cfg.bdf_size = 17;
	cfg.mem_owner = &mo;
	uint8_t tx[128], rx[64], ind[128], seg[35];
	assert(hes_wcn_qmi_fresh(&q));
	assert(hes_wcn_qmi_init(&q, &cfg, server, sizeof(server), 1));
	/* Above succeeds once on the zeroed object; every reuse is refused. */
	assert(q.phase == HES_WLFW_IND_REGISTER && q.txn == 1 && !hes_wcn_qmi_fresh(&q));
	assert(!hes_wcn_qmi_init(&q, &cfg, server, sizeof(server), 1));
	assert(q.phase == HES_WLFW_IND_REGISTER && q.txn == 1 && q.mem_count == 0);
	q.mem_count = 1;
	q.mem[0] = (struct hes_wcn_qmi_mem_grant){ UINT64_C(0x9a000000), 4096, 1 };
	q.mem_size[0] = 4096;
	q.mem_requested = true;
	q.mem_acknowledged = true;
	const struct hes_wcn_qmi saved = q;
	assert(!hes_wcn_qmi_init(&q, &cfg, server, sizeof(server), 1));
	assert(!memcmp(&q, &saved, sizeof(q)) && owner.releases == 0);
	assert(!hes_wcn_qmi_retire_memory(&q, false));
	assert(!memcmp(&q, &saved, sizeof(q)) && owner.releases == 0);
	assert(hes_wcn_qmi_retire_memory(&q, true) && owner.releases == 1);
	assert(hes_wcn_qmi_fresh(&q) && q.phase == HES_WLFW_UNINIT &&
	       !q.fw_ready && !q.fw_mem_ready && !q.waiting && q.txn == 0);
	assert(!hes_wcn_qmi_can_request(&q) && !hes_wcn_qmi_awaiting_indication(&q));
	assert(!hes_wcn_qmi_request(&q, tx, sizeof(tx)));
	assert(!hes_wcn_qmi_response(&q, rx, sizeof(rx)));
	assert(!hes_wcn_qmi_indication(&q, ind, sizeof(ind)));

	/* DONE readiness cannot survive retirement. */
	assert(hes_wcn_qmi_init(&q, &cfg, server, sizeof(server), 2));
	q.mem_count = 1;
	q.mem[0] = (struct hes_wcn_qmi_mem_grant){ UINT64_C(0x9a000000), 4096, 1 };
	q.mem_size[0] = 4096;
	q.phase = HES_WLFW_DONE;
	q.fw_ready = true;
	q.fw_mem_ready = true;
	q.mem_requested = true;
	q.mem_acknowledged = true;
	q.acknowledged = 17;
	assert(!hes_wcn_qmi_retire_memory(&q, false) && owner.releases == 1);
	assert(hes_wcn_qmi_retire_memory(&q, true) && owner.releases == 2);
	assert(hes_wcn_qmi_fresh(&q) && q.phase == HES_WLFW_UNINIT &&
	       !q.fw_ready && !q.fw_mem_ready && q.acknowledged == 0);

	/* Pending RPC with a live grant: false quiesce retains everything. */
	assert(hes_wcn_qmi_init(&q, &cfg, server, sizeof(server), 7));
	q.phase = HES_WLFW_RESPOND_MEM;
	q.txn = 7;
	q.waiting = true;
	q.mem_count = 1;
	q.mem[0] = (struct hes_wcn_qmi_mem_grant){ UINT64_C(0x9a010000), 8192, 4 };
	q.mem_size[0] = 8192;
	q.mem_requested = true;
	const struct hes_wcn_qmi waiting_saved = q;
	assert(!hes_wcn_qmi_retire_memory(&q, false));
	assert(!memcmp(&q, &waiting_saved, sizeof(q)) && owner.releases == 2);
	assert(hes_wcn_qmi_retire_memory(&q, true) && owner.releases == 3);
	assert(hes_wcn_qmi_fresh(&q) && q.phase == HES_WLFW_UNINIT &&
	       !q.waiting && q.txn == 0);

	/* Partial/error state retains grants until quiesce and invalidates FAILED. */
	assert(hes_wcn_qmi_init(&q, &cfg, server, sizeof(server), 9));
	q.phase = HES_WLFW_FAILED;
	q.error = HES_WLFW_ERROR_LOCAL;
	q.mem_count = 1;
	q.mem[0] = (struct hes_wcn_qmi_mem_grant){ UINT64_C(0x9a020000), 4096, 1 };
	q.mem_size[0] = 4096;
	q.mem_requested = true;
	assert(!hes_wcn_qmi_retire_memory(&q, false) && owner.releases == 3);
	assert(hes_wcn_qmi_retire_memory(&q, true) && owner.releases == 4);
	assert(hes_wcn_qmi_fresh(&q) && q.phase == HES_WLFW_UNINIT && q.error == 0);
	assert(hes_wcn_qmi_init(&q, &cfg, server, sizeof(server), 11));
	assert(hes_wcn_qmi_retire_memory(&q, true) && owner.releases == 4);
	assert(hes_wcn_qmi_fresh(&q));

	/* Pending RPC with no grant still cannot leak old state after retire. */
	assert(hes_wcn_qmi_init(&q, &cfg, server, sizeof(server), 13));
	q.phase = HES_WLFW_IND_REGISTER;
	q.waiting = true;
	q.txn = 13;
	assert(hes_wcn_qmi_retire_memory(&q, true) && owner.releases == 4);
	assert(hes_wcn_qmi_fresh(&q));

	/* Offset/size/secure policy is exact even for zero-sized config entries. */
	const size_t se = build_seg(seg, 0x1000, HES_WLFW_MEM_HOST_DDR, NULL, 0);
	assert(se == 9);
	struct hes_wcn_qmi_mem_cfg cfg0 = { 0x1001, 0, 0 };
	size_t sl = build_seg(seg, 0x1000, HES_WLFW_MEM_HOST_DDR, &cfg0, 1);
	size_t pn = wire_request_mem(ind, sizeof(ind), seg, sl, 1);
	struct hes_wcn_qmi_msg m;
	assert(pn && !hes_wcn_qmi_decode(ind, pn, &m));
	cfg0 = (struct hes_wcn_qmi_mem_cfg){ 0xfff, 1, 0 };
	sl = build_seg(seg, 0x1000, HES_WLFW_MEM_HOST_DDR, &cfg0, 1);
	pn = wire_request_mem(ind, sizeof(ind), seg, sl, 1);
	assert(pn && hes_wcn_qmi_decode(ind, pn, &m));
}

static void test_qmi(void)
{
	test_qmi_init_validation();
	test_qmi_flow();
	test_qmi_malformed();
	test_qmi_state_and_owner();
	test_qmi_lifecycle();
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
		if (hes_wcn_bt_setup_init && hes_wcn_bt_setup_run) {
			test_bt_stream();
			test_bt_stream_sweep();
			test_bt_nvm();
			test_bt_setup();
			puts("HES-W00 WCN7850: Bluetooth patch+NVM setup transaction passed");
		} else {
			puts("Bluetooth combined setup tests skipped (link combined setup)");
		}
		puts("HES-W00 WCN7850: Bluetooth TLV, EDL and firmware download passed");
	} else {
		puts("Bluetooth firmware tests skipped (link HesWcn7850BtFw.c)");
	}
#endif
	puts("HES-W00 WCN7850: PCIe, iATU, MHI, BHI/BHIe, QRTR and H4 passed");
	return 0;
}
