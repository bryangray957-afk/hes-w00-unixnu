/* SPDX-License-Identifier: BSD-2-Clause-Patent */
/* Host tests for the freestanding HES-W00 touch code. No device I/O. */
#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "../package/HesTouch/HesButtonsProto.h"
#include "../package/HesTouch/HesTouchProto.h"
#include "../package/HesTouch/HesTouchTrack.h"

#define ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))

static void put16(uint8_t *p, unsigned v)
{
	p[0] = (uint8_t)v;
	p[1] = (uint8_t)(v >> 8);
}

static void put32(uint8_t *p, uint32_t v)
{
	put16(p, v);
	put16(p + 2, v >> 16);
}

static uint16_t read16(const uint8_t *p)
{
	return (uint16_t)(p[0] + 256U * p[1]);
}

static void seal_bytes(uint8_t *p, size_t size)
{
	unsigned sum = 0;
	for (size_t i = 0; i < size - 2; ++i)
		sum += p[i];
	put16(p + size - 2, sum);
}

static void test_read(void)
{
	const uint8_t normal[] = { 0xf1, 0, 1, 5, 0x8c, 0xff, 0xff, 0xff };
	const uint8_t alternate[] = { 0xf1, 0, 1, 4, 0x74, 0xff, 0xff, 0xff };
	uint8_t tx[8201] = { 0 };
	assert(hes_touch_build_read(tx, 8200, HES_TOUCH_ADDR_FRAME, 8192) == 8200);
	assert(!memcmp(tx, normal, sizeof(normal)));
	for (unsigned i = 8; i < 8200; ++i)
		assert(tx[i] == 0xff);
	assert(tx[8200] == 0);
	assert(hes_touch_build_read(tx, 40, HES_TOUCH_ADDR_FRAME_ALT, 32) == 40);
	assert(!memcmp(tx, alternate, sizeof(alternate)));
	assert(!hes_touch_build_read(tx, sizeof(tx), 0x1058c, 8193));
	assert(!hes_touch_build_read(tx, 39, 0x1058c, 32));
	assert(!hes_touch_build_read(tx, 40, 0, 32));
	assert(!hes_touch_build_read(tx, 40, 1, 0));
	assert(!hes_touch_build_read(NULL, 40, 1, 1));
	assert(!hes_touch_build_read(tx, 40, UINT32_MAX - 1, 3));
	assert(hes_touch_build_read(tx, 10, UINT32_MAX - 1, 2) == 10);
	assert(tx[1] == 0xff && tx[2] == 0xff && tx[3] == 0xff && tx[4] == 0xfe);
}

static void test_mailbox(void)
{
	const uint8_t cmds[][3] = { { 0xb5, 1, 0xbe }, { 0xa5, 0, 0xad }, { 0x90, 1, 0x99 } };
	for (unsigned i = 0; i < ARRAY_SIZE(cmds); ++i) {
		uint8_t op = cmds[i][0], value = cmds[i][1];
		uint8_t expected[16] = { [2] = 8, [3] = op, [4] = value, [8] = cmds[i][2] };
		uint8_t box[16], tx[21];
		memset(box, 0xff, sizeof(box));
		assert(hes_touch_op_value(op) == value);
		hes_touch_build_mailbox(box, op, value);
		assert(!memcmp(box, expected, 16));
		assert(hes_touch_build_write(tx, 21, HES_TOUCH_ADDR_COMMAND, box) == 21);
		assert(!memcmp(tx, (uint8_t[]){ 0xf0, 0, 1, 1, 0x74 }, 5));
		assert(!memcmp(tx + 5, expected, 16));
		assert(!hes_touch_build_write(tx, 20, 0x10174, box));
		assert(!hes_touch_build_write(tx, 21, UINT32_MAX - 14, box));
		assert(!hes_touch_build_write(tx, 21, 0x10174, NULL));

		assert(hes_touch_check_ack(box, op, value) == HES_TOUCH_ACK_PENDING);
		box[1] = 2;
		assert(hes_touch_check_ack(box, op, value) == HES_TOUCH_ACK_BUSY);
		box[1] = 3;
		assert(hes_touch_check_ack(box, op, value) == HES_TOUCH_ACK_REFUSED);
		box[1] = 0x80;
		assert(hes_touch_check_ack(box, op, value) == HES_TOUCH_ACK_OK);
		assert(hes_touch_check_ack(box, op ^ 1, value) == HES_TOUCH_ACK_REFUSED);
		assert(hes_touch_check_ack(box, op, value ^ 1) == HES_TOUCH_ACK_REFUSED);
	}
}

static void test_version(void)
{
	uint8_t v[28] = { 0 };
	struct hes_touch_version info;
	assert(hes_touch_parse_version(v, &info) == HES_TOUCH_VERSION_ALL_ZERO);
	memset(v, 0xff, sizeof(v));
	assert(hes_touch_parse_version(v, &info) == HES_TOUCH_VERSION_ALL_ONES);
	v[6] = 1;
	seal_bytes(v, sizeof(v));
	assert(hes_touch_parse_version(v, &info) == HES_TOUCH_VERSION_OK);
	assert(info.variant == 1 && info.frame_address == 0x1058c && info.command_address == 0x10174);
	v[6] = 2;
	assert(hes_touch_parse_version(v, &info) == HES_TOUCH_VERSION_BAD_SUM);
	seal_bytes(v, sizeof(v));
	assert(hes_touch_parse_version(v, &info) == HES_TOUCH_VERSION_OK);
	assert(info.variant == 2 && info.frame_address == 0x10474 && info.command_address == 0x10274);
}

static void test_info(void)
{
	uint8_t data[1024];
	memset(data, 0xff, sizeof(data));
	assert(!hes_touch_info_length(data, 1));
	put16(data, 13);
	assert(!hes_touch_info_length(data, 2));
	put16(data, 1025);
	assert(!hes_touch_info_length(data, 2));
	put16(data, 14);
	assert(hes_touch_info_length(data, 2) == 14);
	seal_bytes(data, 14);
	assert(hes_touch_info_valid(data, 14));
	assert(!hes_touch_info_valid(data, 15));
	put16(data, 1024);
	put32(data + 37, 0x10174);
	put32(data + 1018, 0x1058c);
	seal_bytes(data, sizeof(data)); /* sum wraps 16 bits */
	assert(hes_touch_info_length(data, 2) == sizeof(data));
	assert(hes_touch_info_valid(data, 1024));
	assert(!hes_touch_info_valid(data, 1023));
	assert(hes_touch_info_has_address(data, 1024, HES_TOUCH_ADDR_COMMAND));
	assert(hes_touch_info_has_address(data, 1024, HES_TOUCH_ADDR_FRAME));
	assert(!hes_touch_info_has_address(data, 1024, HES_TOUCH_ADDR_COMMAND_ALT));
	data[1023] ^= 1;
	assert(!hes_touch_info_valid(data, 1024));
	assert(!hes_touch_info_has_address(data, 1024, HES_TOUCH_ADDR_COMMAND));
}

static void header(uint8_t *p, unsigned length, unsigned next, unsigned blocks)
{
	memset(p, 0, 16);
	put16(p + 3, length);
	put16(p + 5, next);
	p[10] = (uint8_t)blocks;
	seal_bytes(p, 16);
}

static void test_header(void)
{
	uint8_t data[16];
	struct hes_touch_header h;
	const unsigned lengths[] = { 18, 19, 20, 21, 8192, 8194 };
	for (unsigned i = 0; i < ARRAY_SIZE(lengths); ++i) {
		unsigned n = lengths[i];
		header(data, n, 8192, 4);
		assert(hes_touch_parse_header(data, 16, &h) == (n == 20 || n == 8192));
		if (n == 20 || n == 8192)
			assert(h.length == n && h.next == 8192 && h.blocks == 4);
	}
	header(data, 20, 19, 0);
	assert(!hes_touch_parse_header(data, 16, &h));
	header(data, 20, 8193, 0);
	assert(!hes_touch_parse_header(data, 16, &h));
	header(data, 20, 21, 0); /* Only the current length needs word alignment. */
	assert(hes_touch_parse_header(data, 16, &h));
	assert(!hes_touch_parse_header(data, 15, &h));
	data[13] ^= 1;
	assert(!hes_touch_parse_header(data, 16, &h));
}

enum {
	MUTUAL_SIZE = 12 + 2 * 28 * 44,
	SELF_SIZE = 14 + 2 * 72
};

static void block(uint8_t *p, unsigned size, unsigned id)
{
	put16(p, size);
	put16(p + 2, id);
}

static void seal_frame(uint8_t *p, unsigned length, unsigned blocks)
{
	header(p, length, 20, blocks);
	uint32_t sum = 0;
	for (unsigned i = 0; i < length - 4; i += 2)
		sum += read16(p + i);
	put32(p + length - 4, sum);
}

static void test_frame(void)
{
	uint8_t storage[8193] = { 0 };
	uint8_t *p = storage + 1; /* also exercise unaligned views */
	struct hes_touch_frame f;
	seal_frame(p, 20, 0);
	assert(hes_touch_parse_frame(p, 20, &f) && !f.mutual && !f.self);
	memset(p + 16, 0xff, 8192 - 16);
	block(p + 16, 8172, 99);
	seal_frame(p, 8192, 1);
	assert(hes_touch_parse_frame(p, 8192, &f) && !f.mutual && !f.self);
	assert(!hes_touch_parse_frame(p, 8191, &f));
	p[4000] ^= 1;
	assert(!hes_touch_parse_frame(p, 8192, &f));
	p[4000] ^= 1;
	p[8191] ^= 1;
	assert(!hes_touch_parse_frame(p, 8192, &f));
}

static void test_bad_blocks(void)
{
	uint8_t p[20 + MUTUAL_SIZE] = { 0 };
	struct hes_touch_frame f;
	const unsigned sizes[] = { 0, 2, 3, MUTUAL_SIZE + 1, 65535 };
	for (unsigned i = 0; i < ARRAY_SIZE(sizes); ++i) {
		block(p + 16, sizes[i], 99);
		seal_frame(p, sizeof(p), 1);
		assert(!hes_touch_parse_frame(p, sizeof(p), &f));
	}
	block(p + 16, MUTUAL_SIZE - 1, 10);
	seal_frame(p, sizeof(p), 1);
	assert(!hes_touch_parse_frame(p, sizeof(p), &f));
	block(p + 16, SELF_SIZE - 1, 21);
	seal_frame(p, sizeof(p), 1);
	assert(!hes_touch_parse_frame(p, sizeof(p), &f));
	block(p + 16, MUTUAL_SIZE, 11);
	seal_frame(p, sizeof(p), 2);
	assert(!hes_touch_parse_frame(p, sizeof(p), &f));
	seal_frame(p, sizeof(p), 1);
	for (size_t n = 0; n < sizeof(p); ++n)
		assert(!hes_touch_parse_frame(p, n, &f));
	assert(hes_touch_parse_frame(p, sizeof(p), &f));
	assert(f.mutual == p + 28 && f.mutual_bank == 1 && !f.self);
}

static void test_last_block(void)
{
	uint8_t p[20 + 2 * (MUTUAL_SIZE + SELF_SIZE) + 4] = { 0 };
	struct hes_touch_frame f;
	uint8_t *last = p + 16 + MUTUAL_SIZE + SELF_SIZE + 4;
	for (unsigned bank = 0; bank < 2; ++bank) {
		block(p + 16, MUTUAL_SIZE, 11 - bank);
		block(p + 16 + MUTUAL_SIZE, SELF_SIZE, 20 + bank);
		block(last - 4, 4, 0x1234);
		block(last, MUTUAL_SIZE, 10 + bank);
		block(last + MUTUAL_SIZE, SELF_SIZE, 21 - bank);
		seal_frame(p, sizeof(p), 5);
		assert(hes_touch_parse_frame(p, sizeof(p), &f));
		assert(f.mutual == last + 12 && f.mutual_bank == bank);
		assert(f.self == last + MUTUAL_SIZE + 14 && f.self_bank == 1 - bank);
	}
}

struct scans {
	struct hes_touch_tracker tracker;
	struct hes_touch_frame frame;
	struct hes_touch_contacts contacts;
	uint8_t mutual[2 * HES_TOUCH_CELLS];
	uint8_t self[2 * HES_TOUCH_SELF_LINES];
	bool present;
};

static void cell(struct scans *s, unsigned col, unsigned row, unsigned value)
{
	assert(col < 28 && row < 44);
	put16(s->mutual + 2 * (col * 44 + row), value);
}

static void start_scans(struct scans *s, unsigned base, bool with_self)
{
	memset(s, 0, sizeof(*s));
	hes_touch_track_init(&s->tracker);
	for (unsigned i = 0; i < HES_TOUCH_CELLS; ++i)
		put16(s->mutual + 2 * i, base);
	s->frame.mutual = s->mutual;
	if (with_self) {
		for (unsigned i = 0; i < HES_TOUCH_SELF_LINES; ++i)
			put16(s->self + 2 * i, 40000);
		s->frame.self = s->self;
	}
}

static void scan(struct scans *s, bool present, unsigned count)
{
	assert(hes_touch_track_step(&s->tracker, &s->frame, &s->present, &s->contacts));
	assert(s->present == present && s->contacts.count == count);
	assert(hes_touch_contacts_valid(&s->contacts));
	if (present)
		assert(s->tracker.quiet_frames == 0);
}

static void calibrate(struct scans *s)
{
	for (unsigned i = 0; i < 8; ++i) {
		assert(!s->tracker.baseline_ready);
		scan(s, false, 0);
	}
	assert(s->tracker.baseline_ready && s->tracker.base_samples == 8);
	assert(hes_touch_track_settled(&s->tracker));
}

static void test_calibration(void)
{
	struct scans s;
	struct hes_touch_tracker *t = &s.tracker;
	start_scans(&s, 30000, true);
	assert(!hes_touch_track_settled(t));
	hes_touch_track_set_paused(t, true);
	scan(&s, false, 0);
	assert(t->base_samples == 0 && t->self_samples == 0);
	hes_touch_track_set_paused(t, false);
	/* Unconditional 8-frame warmup: +-150 raw inter-frame noise must never freeze calibration. */
	for (unsigned i = 0; i < 8; ++i) {
		cell(&s, 0, 0, 30000 + (i & 1 ? 150 : 0));
		scan(&s, false, 0);
	}
	assert(t->baseline_ready && t->self_ready && t->base_samples == 8 && t->self_samples == 8);
	assert(t->baseline[0] == (30075U << 8));
	assert(t->self_base[71] == (40000U << 8));
	hes_touch_track_reset_contacts(t);
	assert(t->quiet_frames == 0 && t->baseline_ready);
	cell(&s, 0, 0, 30200);
	for (unsigned i = 0; i < 4; ++i) {
		assert(!hes_touch_track_settled(t));
		scan(&s, false, 0);
	}
	assert(hes_touch_track_settled(t));
	assert(t->baseline[0] > (30075U << 8));
	s.frame.mutual = NULL;
	assert(!hes_touch_track_step(t, &s.frame, &s.present, &s.contacts));
}

static void test_unsigned_cells(void)
{
	struct scans s;
	start_scans(&s, 32760, false);
	calibrate(&s);
	cell(&s, 10, 9, 32820);
	cell(&s, 11, 9, 32820);
	for (unsigned i = 0; i < 4; ++i)
		scan(&s, false, 0);
	start_scans(&s, 65535, false);
	calibrate(&s);
	for (unsigned x = 0; x < 3; ++x)
		for (unsigned y = 0; y < 3; ++y)
			cell(&s, x, y, x == 1 && y == 1 ? 0 : 1);
	scan(&s, true, 0);
	scan(&s, true, 1);
	assert(s.tracker.slots[0].peak == 65535);
	assert(s.contacts.contact[0].x == 1234 && s.contacts.contact[0].y == 1256);
}

static void test_centroid(void)
{
	struct scans s;
	start_scans(&s, 1000, false);
	calibrate(&s);
	cell(&s, 10, 9, 1800);
	cell(&s, 11, 9, 1800);
	scan(&s, true, 0);
	scan(&s, true, 1);
	assert(s.contacts.contact[0].x == 9051 && s.contacts.contact[0].y == 7959);
	cell(&s, 11, 9, 1400);
	scan(&s, true, 1);
	assert(s.contacts.contact[0].x == 8914 && s.contacts.contact[0].y == 7959);
	assert(s.tracker.baseline[10 * 44 + 9] == (1000U << 8));
	cell(&s, 10, 9, 1000);
	cell(&s, 11, 9, 1000);
	cell(&s, 27, 43, 1800);
	scan(&s, true, 0); /* distant peak must confirm on its own */
	scan(&s, true, 1);
	assert(s.contacts.contact[0].x == 22628 && s.contacts.contact[0].y == 36445);
}

static void test_thresholds(void)
{
	struct scans s;
	start_scans(&s, 0, false);
	calibrate(&s);
	/* Uniform +1000 common-mode shift produces 0 false contacts. */
	for (unsigned i = 0; i < HES_TOUCH_CELLS; ++i)
		put16(s.mutual + 2 * i, 1000);
	scan(&s, false, 0);
	/* Single-row +900 shift produces 0 false contacts after row median removal. */
	for (unsigned i = 0; i < HES_TOUCH_CELLS; ++i)
		put16(s.mutual + 2 * i, 0);
	for (unsigned x = 0; x < HES_TOUCH_COLS; ++x)
		cell(&s, x, 5, 900);
	scan(&s, false, 0);
	for (unsigned x = 0; x < HES_TOUCH_COLS; ++x)
		cell(&s, x, 5, 0);

	cell(&s, 0, 0, 600);
	scan(&s, true, 0);
	cell(&s, 0, 0, 0);
	scan(&s, false, 0);
	cell(&s, 0, 0, 600);
	scan(&s, true, 0);
	scan(&s, true, 1);
	assert(s.contacts.contact[0].x == 411 && s.contacts.contact[0].y == 418);
	cell(&s, 0, 0, 300);
	for (unsigned i = 0; i < 300; ++i)
		scan(&s, true, 1); /* age must not wrap into an unconfirmed state */
	cell(&s, 0, 0, 299);
	scan(&s, false, 0);
	cell(&s, 0, 0, 300);
	scan(&s, false, 0);
}

static void test_self_lines(void)
{
	struct scans s;
	start_scans(&s, 30000, true);
	calibrate(&s);
	put16(s.self + 2 * 71, 39500);
	scan(&s, false, 0); /* self-only change cannot create a contact */
	put16(s.self + 2 * 71, 40000);

	/* Wide self-cap burst (30 lines shifted by +500) suppresses false contacts. */
	cell(&s, 27, 43, 30800);
	for (unsigned k = 0; k < 30; ++k)
		put16(s.self + 2 * k, 40500);
	scan(&s, false, 0);
	scan(&s, false, 0);
	/* Common-mode self bias (+1500 on all 72 lines) suppresses false contacts. */
	for (unsigned k = 0; k < HES_TOUCH_SELF_LINES; ++k)
		put16(s.self + 2 * k, 41500);
	scan(&s, false, 0);
	scan(&s, false, 0);

	/* Localized touch (0 or 2 self lines changed) confirms cleanly in 2 scans. */
	for (unsigned k = 0; k < HES_TOUCH_SELF_LINES; ++k)
		put16(s.self + 2 * k, 40000);
	scan(&s, true, 0);
	scan(&s, true, 1);
	assert(s.tracker.baseline[HES_TOUCH_CELLS - 1] == (30000U << 8));
	put16(s.self + 2 * 70, 40500);
	put16(s.self + 2 * 71, 40500);
	uint32_t ref = s.tracker.self_base[71];
	scan(&s, true, 1);
	assert(s.tracker.self_base[71] == ref);
	s.frame.self = NULL;
	scan(&s, true, 1);
}

static void test_pause(void)
{
	struct scans s;
	start_scans(&s, 1000, false);
	calibrate(&s);
	hes_touch_track_set_paused(&s.tracker, true);
	cell(&s, 0, 0, 1200);
	for (unsigned i = 0; i < 8; ++i)
		scan(&s, false, 0);
	assert(!hes_touch_track_settled(&s.tracker));
	assert(s.tracker.baseline[0] == (1000U << 8));
	cell(&s, 0, 0, 1800);
	scan(&s, true, 0);
	hes_touch_track_set_paused(&s.tracker, true);
	scan(&s, true, 1);
	hes_touch_track_set_paused(&s.tracker, false);
	assert(!s.tracker.quiet_frames && !hes_touch_track_settled(&s.tracker));
	scan(&s, true, 0);
	scan(&s, true, 1);
	hes_touch_track_reset_contacts(&s.tracker);
	scan(&s, true, 0);
}

static void test_ten_fingers(void)
{
	struct scans s;
	start_scans(&s, 0, false);
	calibrate(&s);
	for (unsigned i = 0; i < 10; ++i)
		cell(&s, 2 + 5 * (i % 5), 3 + 20 * (i / 5), 900 + 10 * i);
	scan(&s, true, 0);
	scan(&s, true, 10);
	struct hes_touch_contacts before = s.contacts;
	for (unsigned i = 0; i < 10; ++i) {
		cell(&s, 2 + 5 * (i % 5), 3 + 20 * (i / 5), 0);
		cell(&s, 3 + 5 * (i % 5), 3 + 20 * (i / 5), 1100 - 10 * i);
	}
	cell(&s, 27, 43, 650); /* an eleventh, weaker maximum */
	scan(&s, true, 10);
	for (unsigned i = 0; i < 10; ++i) {
		assert(s.contacts.contact[i].id == before.contact[i].id);
		unsigned dx = s.contacts.contact[i].x - before.contact[i].x;
		assert((dx == 822 || dx == 823) && s.contacts.contact[i].y == before.contact[i].y);
	}
}

static void test_mapping(void)
{
	const uint16_t portrait[4][2] = { {0,0}, {23039,0}, {0,36863}, {23039,36863} };
	const uint16_t cw[4][2] = { {36863,0}, {36863,23039}, {0,0}, {0,23039} };
	const uint16_t ccw[4][2] = { {0,23039}, {0,0}, {36863,23039}, {36863,0} };
	const struct {
		unsigned land, gpu;
		const uint16_t (*corners)[2];
	} modes[] = { {0,1,portrait}, {1,1,cw}, {3,1,ccw}, {1,0,portrait},
	              {3,0,portrait}, {2,1,portrait} };
	struct hes_touch_map m;
	uint16_t x, y;
	for (unsigned i = 0; i < ARRAY_SIZE(modes); ++i) {
		hes_touch_map_init(&m, modes[i].land, modes[i].gpu, 0);
		bool rotated = modes[i].corners != portrait;
		assert(hes_touch_map_x_max(&m) == (rotated ? 36863 : 23039));
		assert(hes_touch_map_y_max(&m) == (rotated ? 23039 : 36863));
		for (unsigned j = 0; j < 4; ++j) {
			hes_touch_map_point(&m, portrait[j][0], portrait[j][1], &x, &y);
			assert(x == modes[i].corners[j][0] && y == modes[i].corners[j][1]);
		}
	}
	for (unsigned orient = 0; orient < 8; ++orient) {
		hes_touch_map_init(&m, 0, 1, orient);
		hes_touch_map_point(&m, 23039, 0, &x, &y);
		unsigned corner = (orient & 4 ? 2 : 1) ^ (orient & 3);
		assert(x == portrait[corner][0] && y == portrait[corner][1]);
	}
	hes_touch_map_init(&m, 1, 1, 3);
	hes_touch_map_point(&m, 123, 456, &x, &y);
	assert(x == 456 && y == 23039 - 123);
}

static void test_packets(void)
{
	struct hes_touch_contacts previous = { 0 }, now = { 0 }, next;
	struct hes_touch_packet packet;
	uint8_t report[HES_TOUCH_REPORT_BYTES];
	assert(sizeof(report) == 64);
	now.count = 10;
	for (unsigned i = 0; i < 10; ++i)
		now.contact[i] = (struct hes_touch_contact){ i, 100 + i, 36863 - i };
	assert(hes_touch_prepare_packet(&previous, &now, &next, &packet));
	assert(next.count == 10 && packet.live == 10 && !packet.lifts);
	hes_touch_encode_report(&packet, 0x81fe, report);
	assert(report[0] == 1 && report[61] == 10 && report[62] == 0xfe && report[63] == 0x81);
	for (unsigned i = 0; i < 10; ++i) {
		const uint8_t *slot = report + 1 + i * 6;
		assert(slot[0] == 7 && slot[1] == i + 1);
		assert(read16(slot + 2) == 100 + i && read16(slot + 4) == 36863 - i);
	}
	previous = next;
	now.contact[3] = now.contact[9];
	assert(!hes_touch_contacts_valid(&now));
	assert(!hes_touch_prepare_packet(&previous, &now, &next, &packet));
	--now.count;
	now.contact[0].x = 1234;
	/* A rejected send leaves previous intact for an identical retry. */
	for (unsigned i = 0; i < 2; ++i) {
		assert(hes_touch_prepare_packet(&previous, &now, &next, &packet));
		assert(next.count == 9 && packet.live == 9 && packet.lifts == 1);
		hes_touch_encode_report(&packet, 7, report);
		assert(report[61] == 10 && report[55] == 4 && report[56] == 4);
		assert(read16(report + 57) == 103 && read16(report + 59) == 36860);
	}
	previous = next;
	assert(hes_touch_prepare_packet(&previous, &now, &next, &packet));
	assert(packet.live == 9 && !packet.lifts);
	now.count = 0;
	assert(hes_touch_prepare_packet(&previous, &now, &next, &packet));
	assert(!packet.live && packet.lifts == 9 && !next.count);
	assert(packet.entry[0].x == 1234);
	previous = next;
	assert(hes_touch_prepare_packet(&previous, &now, &next, &packet));
	assert(!packet.live && !packet.lifts);
	hes_touch_encode_report(&packet, 0, report);
	for (unsigned i = 1; i < 64; ++i)
		assert(report[i] == 0);
	now.count = 11;
	assert(!hes_touch_contacts_valid(&now));
	now.count = 1;
	now.contact[0].id = 10;
	assert(!hes_touch_contacts_valid(&now));
	now.contact[0] = (struct hes_touch_contact){ 9, 36863, 23039 };
	assert(hes_touch_contacts_valid(&now));
	now.contact[0].x++;
	assert(!hes_touch_contacts_valid(&now));
}

/* Decode HID short items independently of the encoder. Accumulate the report
 * bit count from Input items and check the usages at their actual offsets. */
static void check_descriptor(uint32_t x_max, uint32_t y_max)
{
	uint8_t bytes[HES_TOUCH_DESCRIPTOR_MAX];
	size_t len = hes_touch_build_descriptor(bytes, sizeof(bytes), x_max, y_max);
	assert(len && len <= sizeof(bytes));
	assert(!hes_touch_build_descriptor(bytes, len - 1, x_max, y_max));
	assert(hes_touch_build_descriptor(bytes, len, x_max, y_max) == len);
	unsigned size = 0, count = 0, bits = 0, page = 0, usage = 0, fingers = 0, depth = 0;
	unsigned axes = 0, ids = 0;
	uint32_t max = 0;
	for (size_t i = 0; i < len;) {
		uint8_t tag = bytes[i++];
		unsigned n = tag & 3U;
		if (n == 3)
			n = 4;
		assert(i + n <= len && tag != 0x26);
		uint32_t value = 0;
		for (unsigned j = 0; j < n; ++j)
			value |= (uint32_t)bytes[i++] << (8 * j);
		switch (tag) {
		case 0x05: page = value; break;
		case 0x09: usage = value; break;
		case 0xa1:
			assert(page == 13);
			if (depth++ == 0)
				assert(usage == 4 && value == 1);
			else {
				assert(usage == 0x22 && value == 2);
				++fingers;
			}
			break;
		case 0xc0: assert(depth); --depth; break;
		case 0x85: assert(value == 1 && bits == 0); bits = 8; break;
		case 0x75: size = value; break;
		case 0x95: count = value; break;
		case 0x25:
		case 0x27: max = value; break;
		case 0x81:
			if (page == 1) {
				assert(size == 16 && count == 1 && depth == 2);
				assert(usage == (axes % 2 ? 0x31U : 0x30U));
				assert((int32_t)max > 0 && max == (axes % 2 ? y_max : x_max));
				assert(bits == 24 + 48 * (axes / 2) + 16 * (axes % 2));
				++axes;
			} else if (usage == 0x51) {
				assert(bits == 16 + 48 * ids && max == 10 && size == 8 && count == 1);
				++ids;
			} else if (usage == 0x54) {
				assert(bits == 61 * 8 && max == 10 && size == 8 && count == 1);
			} else if (usage == 0x56) {
				assert(bits == 62 * 8 && max == 65535 && size == 16 && count == 1);
			}
			bits += size * count;
			usage = 0;
			break;
		}
	}
	assert(!depth && fingers == 10 && ids == 10 && axes == 20 && bits == 64 * 8);
}

static void test_descriptor(void)
{
	check_descriptor(23039, 36863);
	check_descriptor(36863, 23039);
}

static void test_panel_order(void)
{
	struct hes_panel_gate g = { 0 };
	struct hes_panel_request req;
	assert(!g.dark && !hes_panel_gate_take(&g, &req));
	hes_panel_gate_request(&g, 0, false);
	assert(g.dark);
	uint32_t wake = hes_panel_gate_request(&g, 900, true);
	assert(g.dark && hes_panel_gate_take(&g, &req));
	assert(req.generation == wake && req.level == 900 && req.sync);
	assert(!hes_panel_gate_complete(&g, &req, true, true) && !g.dark);

	hes_panel_gate_request(&g, 100, true);
	hes_panel_gate_request(&g, 0, false);
	assert(hes_panel_gate_take(&g, &req) && !req.level && !req.sync);
	assert(!hes_panel_gate_complete(&g, &req, true, true) && g.unlit && g.dark);
	hes_panel_gate_request(&g, 200, false);
	assert(hes_panel_gate_take(&g, &req));
	hes_panel_gate_request(&g, 0, false); /* blank queued during restore */
	assert(!hes_panel_gate_complete(&g, &req, true, true));
	assert(g.pending && g.dark && !g.unlit);
	assert(hes_panel_gate_take(&g, &req) && !req.level);
	assert(!hes_panel_gate_complete(&g, &req, false, false));
	assert(!g.dark && !g.unlit); /* never triggered */
	struct hes_touch_gate touch = { 0 };
	assert(!hes_touch_gate_set_dark(&touch, g.dark));
	assert(hes_touch_gate_frame(&touch, true, true, true, true) == HES_TOUCH_GATE_PUBLISH);
}

static void test_panel_retry(void)
{
	struct hes_panel_gate g = { 0 };
	struct hes_panel_request req;
	hes_panel_gate_request(&g, 0, true);
	assert(hes_panel_gate_take(&g, &req));
	assert(!hes_panel_gate_complete(&g, &req, false, true)); /* issued but unconfirmed */
	assert(g.dark && g.unlit);
	hes_panel_gate_request(&g, 500, false);
	assert(hes_panel_gate_take(&g, &req));
	assert(hes_panel_gate_complete(&g, &req, false, false));
	for (unsigned i = 1; i <= 10; ++i) {
		assert(g.dark && hes_panel_gate_retry(&g));
		assert(!hes_panel_gate_retry(&g) && g.tries == i);
		assert(hes_panel_gate_take(&g, &req) && req.level == 500);
		assert(hes_panel_gate_complete(&g, &req, false, true) == (i < 10));
	}
	assert(g.dark && !hes_panel_gate_retry(&g));
	hes_panel_gate_request(&g, 600, true);
	assert(!g.tries && hes_panel_gate_take(&g, &req));
	assert(hes_panel_gate_complete(&g, &req, false, true));
	assert(hes_panel_gate_retry(&g) && hes_panel_gate_take(&g, &req));
	assert(!hes_panel_gate_complete(&g, &req, true, true));
	assert(!g.dark && !g.unlit && !hes_panel_gate_wants_retry(&g));
}

static void test_touch_gate(void)
{
	struct hes_touch_gate g = { 0 };
	assert(hes_touch_gate_set_dark(&g, true));
	assert(!hes_touch_gate_set_dark(&g, true));
	assert(hes_touch_gate_frame(&g, true, false, false, true) == HES_TOUCH_GATE_SWALLOW);
	assert(hes_touch_gate_frame(&g, true, true, false, true) == HES_TOUCH_GATE_WAKE);
	for (unsigned i = 0; i < 20; ++i)
		assert(hes_touch_gate_frame(&g, true, true, false, true) == HES_TOUCH_GATE_SWALLOW);
	for (unsigned i = 0; i < 3; ++i)
		assert(hes_touch_gate_frame(&g, false, false, false, true) == HES_TOUCH_GATE_SWALLOW);
	assert(hes_touch_gate_frame(&g, true, true, false, true) == HES_TOUCH_GATE_SWALLOW);
	for (unsigned i = 0; i < 4; ++i)
		assert(hes_touch_gate_frame(&g, false, false, false, true) == HES_TOUCH_GATE_SWALLOW);
	assert(hes_touch_gate_frame(&g, true, true, false, true) == HES_TOUCH_GATE_WAKE);
	hes_touch_gate_idle(&g);
	assert(g.dark && !g.down && !g.woke);
	assert(hes_touch_gate_frame(&g, true, true, false, false) == HES_TOUCH_GATE_SWALLOW);
	assert(!hes_touch_gate_set_dark(&g, false));
	assert(hes_touch_gate_frame(&g, true, true, true, true) == HES_TOUCH_GATE_SWALLOW);
	hes_touch_gate_idle(&g);
	assert(hes_touch_gate_frame(&g, true, true, true, true) == HES_TOUCH_GATE_PUBLISH);
	assert(hes_touch_gate_frame(&g, false, false, false, true) == HES_TOUCH_GATE_PUBLISH);
}

static enum hes_touch_gate_action gate_scan(struct hes_touch_gate *g, struct scans *s)
{
	assert(hes_touch_track_step(&s->tracker, &s->frame, &s->present, &s->contacts));
	return hes_touch_gate_frame(g, s->present, s->contacts.count != 0,
	                            hes_touch_track_settled(&s->tracker), true);
}

static void test_held_across_wake(void)
{
	struct scans s;
	struct hes_touch_gate g = { 0 };
	start_scans(&s, 0, false);
	calibrate(&s);
	assert(hes_touch_gate_set_dark(&g, true));
	hes_touch_track_set_paused(&s.tracker, true);
	cell(&s, 10, 9, 800);
	assert(gate_scan(&g, &s) == HES_TOUCH_GATE_SWALLOW);
	assert(gate_scan(&g, &s) == HES_TOUCH_GATE_WAKE);
	assert(!hes_touch_gate_set_dark(&g, false));
	hes_touch_track_set_paused(&s.tracker, false);
	for (unsigned i = 0; i < 8; ++i)
		assert(gate_scan(&g, &s) == HES_TOUCH_GATE_SWALLOW);
	cell(&s, 10, 9, 0);
	for (unsigned i = 0; i < 3; ++i)
		assert(gate_scan(&g, &s) == HES_TOUCH_GATE_SWALLOW);
	cell(&s, 10, 9, 800);
	assert(gate_scan(&g, &s) == HES_TOUCH_GATE_SWALLOW);
	cell(&s, 10, 9, 0);
	for (unsigned i = 0; i < 4; ++i)
		gate_scan(&g, &s);
	assert(hes_touch_track_settled(&s.tracker));
	cell(&s, 10, 9, 800);
	gate_scan(&g, &s);
	assert(gate_scan(&g, &s) == HES_TOUCH_GATE_PUBLISH && s.contacts.count == 1);
	assert(hes_touch_gate_set_dark(&g, true)); /* cancel a lit touch */
	assert(gate_scan(&g, &s) == HES_TOUCH_GATE_SWALLOW);
}

static void test_clock(void)
{
	assert(hes_touch_dfs_rate(0, 0, 0) == 19200000);
	assert(hes_touch_dfs_rate(0x100, 0, 0) == 600000000);
	assert(hes_touch_dfs_rate(0x603, 0, 0) == 150000000);
	assert(hes_touch_dfs_rate(0x2103, 2, ~3U) == 120000000);
	assert(!hes_touch_dfs_rate(0x2000, 0, 3));
	assert(!hes_touch_dfs_rate(0x200, 1, 1));
	struct hes_touch_clock clk;
	uint32_t rates[8] = { 0 };
	assert(!hes_touch_pick_clock(rates, 1, 10000000, &clk));
	rates[0] = 19200000;
	assert(hes_touch_pick_clock(rates, 1, 10000000, &clk) && clk.actual_hz == 9600000);
	rates[3] = 300000000;
	rates[7] = 600000000;
	assert(hes_touch_pick_clock(rates, 2, 10000000, &clk));
	assert(clk.actual_hz == 10000000 && clk.source_hz == 300000000 && clk.level == 3);
	assert(hes_touch_pick_clock(rates, 1, 5000000, &clk) && clk.actual_hz == 5000000);
	assert(!hes_touch_pick_clock(rates, 1, 0, &clk));
	assert(!hes_touch_pick_clock(rates, 0, 10000000, &clk));
	assert(!hes_touch_pick_clock(rates, 3, 10000000, &clk));
}

static void test_dma(void)
{
	struct hes_touch_dma_result r = { HES_TOUCH_DMA_STATUS_OK, 8200, 8200, true, true };
	unsigned faults = 0;
	assert(hes_touch_dma_judge(&r, &faults) == HES_TOUCH_DMA_GOOD);
	r.status = HES_TOUCH_DMA_STATUS_TIMEOUT;
	assert(hes_touch_dma_judge(&r, &faults) == HES_TOUCH_DMA_RECOVER && faults == 1);
	r.status = HES_TOUCH_DMA_STATUS_OK;
	r.moved--;
	assert(hes_touch_dma_judge(&r, &faults) == HES_TOUCH_DMA_RECOVER && faults == 2);
	r.moved++;
	assert(hes_touch_dma_judge(&r, &faults) == HES_TOUCH_DMA_GOOD && !faults);
	r.context_ok = false;
	assert(hes_touch_dma_judge(&r, &faults) == HES_TOUCH_DMA_HALT);
	r.context_ok = true;
	r.status = HES_TOUCH_DMA_STATUS_BUS_ERROR;
	assert(hes_touch_dma_judge(&r, &faults) == HES_TOUCH_DMA_HALT);
	r.status = HES_TOUCH_DMA_STATUS_TIMEOUT;
	r.engine_idle = false;
	assert(hes_touch_dma_judge(&r, &faults) == HES_TOUCH_DMA_HALT);
	r.engine_idle = true;
	r.moved = 8201;
	assert(hes_touch_dma_judge(&r, &faults) == HES_TOUCH_DMA_HALT);
	r.moved = 0;
	faults = 0;
	for (unsigned i = 1; i <= 3; ++i) {
		assert(hes_touch_dma_judge(&r, &faults) == (i == 3 ? HES_TOUCH_DMA_HALT : HES_TOUCH_DMA_RECOVER));
		assert(faults == i);
	}
}


static void test_smmu(void)
{
	/* Valid SM8850P-style SMMU geometry: 128 streams, 80 banks, first_bank=0,
	 * global_pages = 2 << 5 = 64 (actually need >= banks, so test 64 banks). */
	const uint32_t valid_id0 = 0x48000000U | 64U;
	const uint32_t valid_id1 = (5U << 28) | (2U << 16) | 48U; /* 64 global pages, first_bank=2, 48 banks */
	const uint32_t valid_id2 = 0x1000U | 0x222U; /* 4 KiB pages, 40-bit IPS/IAS/UBS <= 5 */
	struct hes_touch_smmu_geometry geo = { 0 };
	assert(hes_touch_smmu_geometry(0U, valid_id0, valid_id1, valid_id2, &geo) == HES_TOUCH_SMMU_OK);
	assert(geo.streams == 64U && geo.banks == 48U && geo.first_bank == 2U && geo.global_pages == 64U);

	/* Disabled SMMU (CR0.CLIENTPD bit 0) */
	assert(hes_touch_smmu_geometry(1U, valid_id0, valid_id1, valid_id2, &geo) == HES_TOUCH_SMMU_DISABLED);
	/* Unsupported CR0/ID0/ID1/ID2 flags */
	assert(hes_touch_smmu_geometry(8U, valid_id0, valid_id1, valid_id2, &geo) == HES_TOUCH_SMMU_UNSUPPORTED);
	assert(hes_touch_smmu_geometry(0U, 0U, valid_id1, valid_id2, &geo) == HES_TOUCH_SMMU_UNSUPPORTED);
	assert(hes_touch_smmu_geometry(0U, valid_id0, valid_id1 | 0x80000000U, valid_id2, &geo) == HES_TOUCH_SMMU_UNSUPPORTED);
	assert(hes_touch_smmu_geometry(0U, valid_id0, valid_id1, valid_id2 & ~0x1000U, &geo) == HES_TOUCH_SMMU_UNSUPPORTED);
	assert(hes_touch_smmu_geometry(0U, valid_id0, valid_id1, 0x1006U, &geo) == HES_TOUCH_SMMU_UNSUPPORTED);
	/* Geometry bounds */
	assert(hes_touch_smmu_geometry(0U, 0x48000000U, valid_id1, valid_id2, &geo) == HES_TOUCH_SMMU_GEOMETRY);
	assert(hes_touch_smmu_geometry(0U, 0x48000000U | 129U, valid_id1, valid_id2, &geo) == HES_TOUCH_SMMU_GEOMETRY);
	assert(hes_touch_smmu_geometry(0U, valid_id0, (5U << 28) | (5U << 16) | 4U, valid_id2, &geo) == HES_TOUCH_SMMU_GEOMETRY);
	assert(hes_touch_smmu_geometry(0U, valid_id0, (1U << 28) | 8U, valid_id2, &geo) == HES_TOUCH_SMMU_GEOMETRY);

	/* Plan: skips banks < first_bank (0,1), skips stream-reserved bank 2 and active SCTLR bank 3 -> picks bank 4 */
	static struct hes_touch_smmu_census c;
	memset(&c, 0, sizeof(c));
	c.id0 = 0x48000000U | 4U;
	c.id1 = (2U << 28) | (2U << 16) | 6U; /* 8 global pages, first_bank=2, 6 banks */
	c.id2 = valid_id2;
	c.smr[0] = 0x80000000U | 0x0040U; /* live SID 0x40 -> bank 2 */
	c.s2cr[0] = 2U;
	c.sctlr[3] = 1U;                  /* active stage-1 bank 3 with no stream entry */
	struct hes_touch_smmu_plan plan = { 0 };
	assert(hes_touch_smmu_plan(&c, HES_TOUCH_SMMU_SID, &plan) == HES_TOUCH_SMMU_OK);
	assert(plan.bank == 4U && plan.stream == 1U && !plan.reuse_stream);

	/* Exact idle stream entry for target SID is reused (e.g. bypass type=1) */
	c.smr[2] = 0x80000000U | HES_TOUCH_SMMU_SID;
	c.s2cr[2] = (1U << 16);
	assert(hes_touch_smmu_plan(&c, HES_TOUCH_SMMU_SID, &plan) == HES_TOUCH_SMMU_OK);
	assert(plan.bank == 4U && plan.stream == 2U && plan.reuse_stream);

	/* Ambiguous: active bank referenced by exact SID stream entry */
	c.s2cr[2] = 3U; /* type 0, bank 3 has sctlr bit 0 set */
	assert(hes_touch_smmu_plan(&c, HES_TOUCH_SMMU_SID, &plan) == HES_TOUCH_SMMU_AMBIGUOUS);

	/* Ambiguous: masked SMR matching target SID */
	c.s2cr[2] = (1U << 16);
	c.smr[2] = 0x80000000U | (0x000FU << 16) | (HES_TOUCH_SMMU_SID & ~0x000FU);
	assert(hes_touch_smmu_plan(&c, HES_TOUCH_SMMU_SID, &plan) == HES_TOUCH_SMMU_AMBIGUOUS);

	/* Ambiguous: duplicate exact SID entry */
	c.smr[2] = 0x80000000U | HES_TOUCH_SMMU_SID;
	c.smr[3] = 0x80000000U | HES_TOUCH_SMMU_SID;
	c.s2cr[3] = (1U << 16);
	assert(hes_touch_smmu_plan(&c, HES_TOUCH_SMMU_SID, &plan) == HES_TOUCH_SMMU_AMBIGUOUS);

	/* No free stream */
	c.smr[1] = 0x80000000U | 0x0060U;
	c.s2cr[1] = 4U;
	c.smr[2] = 0x80000000U | 0x0061U;
	c.s2cr[2] = 5U;
	c.smr[3] = 0x80000000U | 0x0062U;
	c.s2cr[3] = (1U << 16);
	assert(hes_touch_smmu_plan(&c, HES_TOUCH_SMMU_SID, &plan) == HES_TOUCH_SMMU_NO_STREAM);

	/* No free bank */
	c.smr[3] = 0U;
	c.s2cr[3] = 0U;
	assert(hes_touch_smmu_plan(&c, HES_TOUCH_SMMU_SID, &plan) == HES_TOUCH_SMMU_NO_BANK);

	/* Page tables: L1->L2->L3, TX read-only, RX read-write, guard pages unmapped */
	static uint64_t l1[HES_TOUCH_TABLE_ENTRIES];
	static uint64_t l2[HES_TOUCH_TABLE_ENTRIES];
	static uint64_t l3[HES_TOUCH_TABLE_ENTRIES];
	uint64_t *tables[HES_TOUCH_TABLE_PAGES] = { l1, l2, l3 };
	const uint64_t table_pa[HES_TOUCH_TABLE_PAGES] = { 0x90000000ULL, 0x90001000ULL, 0x90002000ULL };
	const uint64_t tx_pa[HES_TOUCH_DMA_PAGES] = { 0x90010000ULL, 0x90011000ULL, 0x90012000ULL };
	const uint64_t rx_pa[HES_TOUCH_DMA_PAGES] = { 0x90020000ULL, 0x90021000ULL, 0x90022000ULL };

	/* Reject unaligned / duplicate / >36-bit PAs */
	uint64_t bad_tx[HES_TOUCH_DMA_PAGES] = { 0x90010001ULL, 0x90011000ULL, 0x90012000ULL };
	assert(!hes_touch_smmu_build_tables(tables, table_pa, bad_tx, rx_pa));
	bad_tx[0] = table_pa[0];
	assert(!hes_touch_smmu_build_tables(tables, table_pa, bad_tx, rx_pa));
	bad_tx[0] = 1ULL << 36;
	assert(!hes_touch_smmu_build_tables(tables, table_pa, bad_tx, rx_pa));

	assert(hes_touch_smmu_build_tables(tables, table_pa, tx_pa, rx_pa));
	const unsigned l1i = HES_TOUCH_IOVA_TX >> 30;
	const unsigned l2i = (HES_TOUCH_IOVA_TX >> 21) & 511U;
	const unsigned txi = (HES_TOUCH_IOVA_TX >> 12) & 511U;
	const unsigned rxi = (HES_TOUCH_IOVA_RX >> 12) & 511U;
	assert(l1[l1i] == (table_pa[1] | 3U));
	assert(l2[l2i] == (table_pa[2] | 3U));
	for (unsigned i = 0; i < HES_TOUCH_TABLE_ENTRIES; ++i) {
		if (i != l1i) assert(l1[i] == 0ULL);
		if (i != l2i) assert(l2[i] == 0ULL);
		const bool in_tx = (i >= txi && i < txi + HES_TOUCH_DMA_PAGES);
		const bool in_rx = (i >= rxi && i < rxi + HES_TOUCH_DMA_PAGES);
		if (!in_tx && !in_rx) assert(l3[i] == 0ULL);
	}
	assert(txi == 0U ? l2[l2i - 1U] == 0ULL : l3[txi - 1U] == 0ULL);
	assert(l3[txi + HES_TOUCH_DMA_PAGES] == 0ULL);
	assert(l3[rxi - 1U] == 0ULL && l3[rxi + HES_TOUCH_DMA_PAGES] == 0ULL);
	for (unsigned i = 0; i < HES_TOUCH_DMA_PAGES; ++i) {
		assert((l3[txi + i] & 0x0000000FFFFFF000ULL) == tx_pa[i]);
		assert((l3[txi + i] & 3U) == 3U && (l3[txi + i] & (1ULL << 7)) != 0ULL);
		assert((l3[rxi + i] & 0x0000000FFFFFF000ULL) == rx_pa[i]);
		assert((l3[rxi + i] & 3U) == 3U && (l3[rxi + i] & (1ULL << 7)) == 0ULL);
	}
}

static void test_buttons(void)
{
	static const uint8_t expected[] = {
		/* Consumer Control, report 2 */
		0x05, 0x0C, 0x09, 0x01, 0xA1, 0x01, 0x85, 0x02,
		0x09, 0x40, 0x09, 0x30, 0x09, 0xE9, 0x09, 0xEA,
		0x15, 0x00, 0x25, 0x01, 0x75, 0x01, 0x95, 0x04,
		0x81, 0x02, 0x75, 0x04, 0x95, 0x01, 0x81, 0x03, 0xC0,
		/* Generic Desktop System Control, report 3, System Sleep */
		0x05, 0x01, 0x09, 0x80, 0xA1, 0x01, 0x85, 0x03,
		0x09, 0x82, 0x15, 0x00, 0x25, 0x01, 0x75, 0x01,
		0x95, 0x01, 0x81, 0x02, 0x75, 0x07, 0x95, 0x01, 0x81, 0x03, 0xC0
	};
	uint8_t desc[HES_BTN_DESCRIPTOR_BYTES];
	assert(HES_BTN_REPORT_ID == 2U && HES_BTN_REPORT_BYTES == 2U);
	assert(HES_BTN_SLEEP_REPORT_ID == 3U && HES_BTN_SLEEP_REPORT_BYTES == 2U);
	assert(sizeof(desc) == sizeof(expected));
	assert(hes_buttons_build_descriptor(NULL, sizeof(desc)) == 0U);
	assert(hes_buttons_build_descriptor(desc, sizeof(desc) - 1U) == 0U);
	assert(hes_buttons_build_descriptor(desc, sizeof(desc)) == HES_BTN_DESCRIPTOR_BYTES);
	assert(memcmp(desc, expected, sizeof(expected)) == 0);

	/* Raw decode: Vol+ active-low bit 0, PON KPDPWR=0x80, RESIN=0x40. */
	assert(hes_buttons_decode_raw(1U, 0xC0U, false) == 0U);
	assert(hes_buttons_decode_raw(0U, 0x00U, false) == HES_BTN_VOL_UP);
	assert(hes_buttons_decode_raw(1U, HES_BTN_PON_PWR_BIT, true) == HES_BTN_POWER);
	assert(hes_buttons_decode_raw(1U, HES_BTN_PON_RESIN_BIT, true) == HES_BTN_VOL_DOWN);
	assert(hes_buttons_decode_raw(0U, 0xC0U, true) ==
	       (HES_BTN_VOL_UP | HES_BTN_POWER | HES_BTN_VOL_DOWN));

	/* 2-sample debounce + awake Vol+/Vol-/Power transitions. */
	struct hes_buttons_state st = {0};
	uint8_t mask = 0U;
	bool changed = false, wake = false;
	hes_buttons_step(&st, HES_BTN_VOL_UP, false, &mask, &changed, &wake);
	assert(!changed && !wake && mask == 0U);
	hes_buttons_step(&st, HES_BTN_VOL_UP, false, &mask, &changed, &wake);
	assert(changed && !wake && mask == HES_BTN_VOL_UP);
	hes_buttons_step(&st, 0U, false, &mask, &changed, &wake);
	assert(!changed && mask == HES_BTN_VOL_UP);
	hes_buttons_step(&st, 0U, false, &mask, &changed, &wake);
	assert(changed && mask == 0U);

	/* Dark-panel Power press wakes and stays suppressed until debounced release. */
	hes_buttons_step(&st, HES_BTN_POWER, true, &mask, &changed, &wake);
	assert(!changed && !wake && mask == 0U);
	hes_buttons_step(&st, HES_BTN_POWER, true, &mask, &changed, &wake);
	assert(!changed && wake && mask == 0U);
	hes_buttons_step(&st, HES_BTN_POWER, false, &mask, &changed, &wake);
	assert(!changed && !wake && mask == 0U);
	hes_buttons_step(&st, 0U, false, &mask, &changed, &wake);
	assert(!changed && !wake && mask == 0U);
	hes_buttons_step(&st, 0U, false, &mask, &changed, &wake);
	assert(!changed && !wake && mask == 0U);

	/* Awake Power press passes through cleanly after release. */
	hes_buttons_step(&st, HES_BTN_POWER, false, &mask, &changed, &wake);
	assert(!changed && !wake);
	hes_buttons_step(&st, HES_BTN_POWER, false, &mask, &changed, &wake);
	assert(changed && !wake && mask == HES_BTN_POWER);
}

int main(void)
{
	test_read();
	test_mailbox();
	test_version();
	test_info();
	test_header();
	test_frame();
	test_bad_blocks();
	test_last_block();
	test_calibration();
	test_unsigned_cells();
	test_centroid();
	test_thresholds();
	test_self_lines();
	test_pause();
	test_ten_fingers();
	test_mapping();
	test_packets();
	test_descriptor();
	test_panel_order();
	test_panel_retry();
	test_touch_gate();
	test_held_across_wake();
	test_clock();
	test_dma();
	test_smmu();
	test_buttons();
	puts("test_hes_touch_proto: all 26 test groups passed");
	return 0;
}
