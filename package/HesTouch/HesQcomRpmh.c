/* SPDX-License-Identifier: BSD-2-Clause-Patent */
/* Ported from UniXNU-baldur package/BaldurPlatformIpc/BaldurQcomRpmh.c
 * (BSD-2-Clause-Patent); see HesQcomRpmh.h. */
#include "HesQcomRpmh.h"

#define CMD_DB_DATA             144U
#define CMD_DB_SLAVES           8U
#define CMD_DB_ENTRY            24U

#define MSGID_WRITE_RESPONSE    (8U | (1U << 8) | (1U << 16)) /* 4 bytes, response requested, write */
#define CONTROL_ACTIVE_MODE     (1U << 16)
#define CONTROL_TRIGGER         (1U << 24)

static uint16_t
le16(const uint8_t *p)
{
	return (uint16_t)(p[0] | (uint32_t)p[1] << 8);
}

static uint32_t
le32(const uint8_t *p)
{
	return (uint32_t)le16(p) | (uint32_t)le16(p + 2) << 16;
}

static int
fits(size_t at, size_t length, size_t size)
{
	return at <= size && length <= size - at;
}

/* Header: u32 version, u32 magic, 8 slave records of 16 bytes (u16 id, header
 * offset, data offset, entry count, version, reserved[3]), u32 checksum, u32
 * reserved, then the data area the offsets count from (byte 144). Entries are 24
 * bytes: an 8-byte id, two u32 priorities, u32 address, u16 aux length, u16 aux
 * offset. */
int
hes_rpmh_cmd_db_find(const uint8_t *db, size_t bytes, const char *name, struct hes_rpmh_resource *out)
{
	if (!db || !name || !out) {
		return HES_RPMH_ARGUMENT;
	}
	if (bytes < CMD_DB_DATA || le32(db + 4) != HES_CMD_DB_MAGIC) {
		return HES_RPMH_NO_DB;
	}
	char id[8] = { 0 };
	for (unsigned i = 0; i < 8 && name[i]; ++i) {
		id[i] = name[i];
	}
	for (unsigned s = 0; s < CMD_DB_SLAVES; ++s) {
		const uint8_t *slave = db + 8 + 16U * s;
		if (!le16(slave)) {
			break;
		}
		const size_t heads = CMD_DB_DATA + (size_t)le16(slave + 2);
		const size_t data = CMD_DB_DATA + (size_t)le16(slave + 4);
		const size_t count = le16(slave + 6);
		if (!fits(heads, count * CMD_DB_ENTRY, bytes)) {
			return HES_RPMH_CORRUPT;
		}
		for (size_t e = 0; e < count; ++e) {
			const uint8_t *entry = db + heads + CMD_DB_ENTRY * e;
			unsigned same = 1;
			for (unsigned i = 0; i < 8 && same; ++i) {
				same = entry[i] == (uint8_t)id[i];
			}
			if (!same) {
				continue;
			}
			struct hes_rpmh_resource r = { 0 };
			r.address = le32(entry + 16);
			const size_t length = le16(entry + 20);
			const size_t at = data + le16(entry + 22);
			if (!r.address || !fits(at, length, bytes)) {
				return HES_RPMH_CORRUPT;
			}
			for (size_t l = 0; l + 1 < length && r.level_count < HES_RPMH_MAX_LEVELS; l += 2) {
				const uint16_t level = le16(db + at + l);
				if (r.level_count && !level) {
					break; /* the list is zero padded */
				}
				r.levels[r.level_count++] = level;
			}
			*out = r;
			return HES_RPMH_OK;
		}
	}
	return HES_RPMH_MISSING;
}

int
hes_rpmh_level_index(const struct hes_rpmh_resource *r, uint32_t level, uint32_t *index)
{
	if (!r->level_count) {
		return HES_RPMH_NO_LEVEL;
	}
	if (!level) {
		*index = 0;
		return HES_RPMH_OK;
	}
	for (unsigned i = 0; i < r->level_count; ++i) {
		if (r->levels[i] >= level) {
			*index = i;
			return HES_RPMH_OK;
		}
	}
	*index = r->level_count - 1;
	return HES_RPMH_OK;
}

struct hes_rsc_layout
hes_rpmh_rsc_layout(uint32_t drv_id)
{
	if (((drv_id >> 16) & 0xffU) >= 3U) {
		return (struct hes_rsc_layout){
			.tcs_stride = 672, .cmd_stride = 24, .irq_status = 0x04, .irq_clear = 0x08,
			.wait_for_cmpl = 0x20, .control = 0x24, .status = 0x28, .cmd_enable = 0x2c,
			.cmd_msgid = 0x34, .cmd_addr = 0x38, .cmd_data = 0x3c, .cmd_status = 0x40,
		};
	}
	return (struct hes_rsc_layout){
		.tcs_stride = 672, .cmd_stride = 20, .irq_status = 0x04, .irq_clear = 0x08,
		.wait_for_cmpl = 0x10, .control = 0x14, .status = 0x18, .cmd_enable = 0x1c,
		.cmd_msgid = 0x30, .cmd_addr = 0x34, .cmd_data = 0x38, .cmd_status = 0x3c,
	};
}

unsigned
hes_rpmh_active_request(const struct hes_rsc_layout *l, unsigned tcs,
                        const uint32_t *addresses, const uint32_t *values, unsigned count,
                        struct hes_rpmh_write *w, unsigned capacity)
{
	if (!count || count > HES_RPMH_MAX_COMMANDS || capacity < 3U * count + 6U) {
		return 0;
	}
	const uint32_t base = l->tcs_stride * tcs;
	unsigned n = 0;
	/* The control register is cleared before the TCS is reprogrammed, then set to
	 * active mode and only after that triggered. */
	w[n++] = (struct hes_rpmh_write){ base + l->control, 0 };
	w[n++] = (struct hes_rpmh_write){ l->irq_clear, 1U << tcs };
	for (unsigned c = 0; c < count; ++c) {
		const uint32_t cmd = base + l->cmd_stride * c;
		w[n++] = (struct hes_rpmh_write){ cmd + l->cmd_msgid, MSGID_WRITE_RESPONSE };
		w[n++] = (struct hes_rpmh_write){ cmd + l->cmd_addr, addresses[c] };
		w[n++] = (struct hes_rpmh_write){ cmd + l->cmd_data, values[c] };
	}
	const uint32_t mask = (1U << count) - 1U;
	w[n++] = (struct hes_rpmh_write){ base + l->wait_for_cmpl, mask };
	w[n++] = (struct hes_rpmh_write){ base + l->cmd_enable, mask };
	w[n++] = (struct hes_rpmh_write){ base + l->control, CONTROL_ACTIVE_MODE };
	w[n++] = (struct hes_rpmh_write){ base + l->control, CONTROL_ACTIVE_MODE | CONTROL_TRIGGER };
	return n;
}

unsigned
hes_rpmh_finish(const struct hes_rsc_layout *l, unsigned tcs, struct hes_rpmh_write *w, unsigned capacity)
{
	if (capacity < 3) {
		return 0;
	}
	const uint32_t base = l->tcs_stride * tcs;
	w[0] = (struct hes_rpmh_write){ l->irq_clear, 1U << tcs };
	w[1] = (struct hes_rpmh_write){ base + l->control, 0 };
	w[2] = (struct hes_rpmh_write){ base + l->cmd_enable, 0 };
	return 3;
}
