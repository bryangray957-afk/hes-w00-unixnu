/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#include "HesPowerProto.h"

struct property {
	uint32_t opcode;
	uint32_t id;
};

static const struct property properties[HES_POWER_FIELDS] = {
	[HES_BAT_STATUS]   = { HES_BATTMGR_BATTERY_GET,  0U },
	[HES_BAT_PRESENT]  = { HES_BATTMGR_BATTERY_GET,  2U },
	[HES_BAT_CAPACITY] = { HES_BATTMGR_BATTERY_GET,  4U },
	[HES_BAT_VOLTAGE]  = { HES_BATTMGR_BATTERY_GET,  7U },
	[HES_BAT_CURRENT]  = { HES_BATTMGR_BATTERY_GET,  9U },
	[HES_BAT_TEMP]     = { HES_BATTMGR_BATTERY_GET, 12U },
	[HES_USB_ONLINE]   = { HES_BATTMGR_USB_GET,      0U },
	[HES_USB_VOLTAGE]  = { HES_BATTMGR_USB_GET,      1U },
	[HES_USB_CURRENT]  = { HES_BATTMGR_USB_GET,      3U }
};

#define FIELD_BIT(f) (UINT32_C(1) << (f))
_Static_assert(HES_POWER_FIELDS < 32, "poll mask must fit");

static uint32_t get_le32(const uint8_t *p)
{
	return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
	       ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static void put_le32(uint8_t *p, uint32_t word)
{
	for (unsigned i = 0; i < 4; ++i)
		p[i] = (uint8_t)(word >> (8U * i));
}

bool hes_power_gauge_request(uint8_t *dst, size_t size)
{
	if (!dst || size < HES_HONOR_GAUGE_REQ_BYTES)
		return false;
	put_le32(dst, HES_HONOR_GAUGE_OWNER);
	put_le32(dst + 4, 1U);
	put_le32(dst + 8, HES_HONOR_GAUGE_GET);
	put_le32(dst + 12, HES_HONOR_GAUGE_PROPERTY);
	put_le32(dst + 16, HES_HONOR_GAUGE_DATA_BYTES);
	return true;
}

bool hes_power_gauge_valid(const struct hes_honor_gauge *sample)
{
	/* .117's unconfigured gauge reports 4000 mAh, sometimes with a plausible
	 * remaining value. A real 50% reading is allowed once the pack is valid. */
	return sample && sample->capacity_hundredths <= 10000U &&
	       sample->full_mah >= 1000U && sample->full_mah <= 20000U &&
	       sample->full_mah != 4000U && sample->remaining_mah <= sample->full_mah;
}

enum hes_honor_gauge_result hes_power_gauge_response(
    const uint8_t *src, size_t size, struct hes_honor_gauge *out)
{
	if (!src || !out || size < 16U || get_le32(src) != HES_HONOR_GAUGE_OWNER ||
	    get_le32(src + 4) != 1U || get_le32(src + 8) != HES_HONOR_GAUGE_GET ||
	    get_le32(src + 12) != HES_HONOR_GAUGE_PROPERTY)
		return HES_HONOR_GAUGE_IGNORE;
	if (size != HES_HONOR_GAUGE_RESP_BYTES ||
	    get_le32(src + 528) != HES_HONOR_GAUGE_DATA_BYTES || get_le32(src + 16) != 1U)
		return HES_HONOR_GAUGE_REJECTED;
	const struct hes_honor_gauge sample = {
		.capacity_hundredths = get_le32(src + 20),
		.full_mah = get_le32(src + 36),
		.remaining_mah = get_le32(src + 48)
	};
	if (!hes_power_gauge_valid(&sample))
		return HES_HONOR_GAUGE_REJECTED;
	*out = sample;
	return HES_HONOR_GAUGE_VALID;
}

static bool get_opcode(uint32_t opcode)
{
	return opcode == HES_BATTMGR_BATTERY_GET || opcode == HES_BATTMGR_USB_GET;
}

bool hes_power_encode_header(uint8_t *dst, size_t size, uint32_t opcode)
{
	if (!dst || size < HES_BATTMGR_HEADER_BYTES || !get_opcode(opcode))
		return false;
	put_le32(dst, HES_BATTMGR_OWNER);
	put_le32(dst + 4, HES_BATTMGR_REQ_RESP);
	put_le32(dst + 8, opcode);
	return true;
}

bool hes_power_decode_header(const uint8_t *src, size_t size, uint32_t *opcode)
{
	if (!src || !opcode || size < HES_BATTMGR_HEADER_BYTES ||
	    get_le32(src) != HES_BATTMGR_OWNER || get_le32(src + 4) != HES_BATTMGR_REQ_RESP ||
	    !get_opcode(get_le32(src + 8)))
		return false;
	*opcode = get_le32(src + 8);
	return true;
}

bool hes_power_encode_request(uint8_t *dst, size_t size, enum hes_power_field field)
{
	if ((unsigned)field >= HES_POWER_FIELDS || size < HES_BATTMGR_PACKET_BYTES ||
	    !hes_power_encode_header(dst, size, properties[field].opcode))
		return false;
	put_le32(dst + 12, 0U); /* battery index */
	put_le32(dst + 16, properties[field].id);
	put_le32(dst + 20, 0U);
	return true;
}

bool hes_power_decode_request(const uint8_t *src, size_t size, enum hes_power_field *field)
{
	uint32_t opcode;
	if (!field || size != HES_BATTMGR_PACKET_BYTES ||
	    !hes_power_decode_header(src, size, &opcode) ||
	    get_le32(src + 12) != 0U || get_le32(src + 20) != 0U)
		return false;
	const uint32_t id = get_le32(src + 16);
	for (unsigned i = 0; i < HES_POWER_FIELDS; ++i) {
		if (properties[i].opcode == opcode && properties[i].id == id) {
			*field = (enum hes_power_field)i;
			return true;
		}
	}
	return false;
}

bool hes_power_encode_response(uint8_t *dst, size_t size, enum hes_power_field field,
                               int32_t raw, uint32_t result)
{
	if ((unsigned)field >= HES_POWER_FIELDS || size < HES_BATTMGR_PACKET_BYTES ||
	    !hes_power_encode_header(dst, size, properties[field].opcode))
		return false;
	put_le32(dst + 12, properties[field].id);
	put_le32(dst + 16, (uint32_t)raw);
	put_le32(dst + 20, result);
	return true;
}

bool hes_power_decode_response(const uint8_t *src, size_t size, enum hes_power_field expected,
                               struct hes_power_poll *poll)
{
	uint32_t opcode;
	if (!poll || (unsigned)expected >= HES_POWER_FIELDS)
		return false;
	poll->valid &= ~FIELD_BIT(expected);
	if (size != HES_BATTMGR_PACKET_BYTES || !hes_power_decode_header(src, size, &opcode) ||
	    opcode != properties[expected].opcode || get_le32(src + 12) != properties[expected].id ||
	    get_le32(src + 20) != 0U)
		return false;
	/* Avoid an implementation-defined unsigned-to-signed conversion. */
	const uint32_t value = get_le32(src + 16);
	poll->raw[expected] = value <= INT32_MAX ? (int32_t)value : -1 - (int32_t)(UINT32_MAX - value);
	poll->valid |= FIELD_BIT(expected);
	return true;
}

bool hes_power_is_placeholder_gauge(const struct hes_power_poll *poll)
{
	/* Boot #5: capacity stays frozen even when temperature updates. */
	return poll && (poll->valid & FIELD_BIT(HES_BAT_CAPACITY)) != 0U &&
	       poll->raw[HES_BAT_CAPACITY] == 5000;
}

bool hes_power_read_battery(const struct hes_power_poll *poll,
                            const struct hes_battery_format *format, struct hes_battery *out)
{
	const uint32_t required = FIELD_BIT(HES_BAT_STATUS) | FIELD_BIT(HES_BAT_PRESENT) |
	    FIELD_BIT(HES_BAT_CAPACITY) | FIELD_BIT(HES_BAT_VOLTAGE) |
	    FIELD_BIT(HES_BAT_CURRENT) | FIELD_BIT(HES_BAT_TEMP);
	if (!poll || !format || !out || (poll->valid & required) != required ||
	    (format->units_per_percent != 1U && format->units_per_percent != 100U) ||
	    (format->units_per_c != 10U && format->units_per_c != 100U) ||
	    (format->units_per_ma != 1U && format->units_per_ma != 1000U) ||
	    (format->polarity != HES_POSITIVE_CHARGES && format->polarity != HES_NEGATIVE_CHARGES))
		return false;

	const bool honor = poll->gauge_valid && hes_power_gauge_valid(&poll->gauge);
	if (!honor && hes_power_is_placeholder_gauge(poll))
		return false;

	const int32_t *v = poll->raw;
	const int32_t status = v[HES_BAT_STATUS];
	const int32_t scale = (int32_t)format->units_per_c;
	const int64_t max_current = INT64_C(30000) * (int64_t)format->units_per_ma;
	if (v[HES_BAT_PRESENT] != 1 || status < HES_BAT_CHARGING || status > HES_BAT_FULL ||
	    (!honor && (v[HES_BAT_CAPACITY] < 0 ||
	     (uint32_t)v[HES_BAT_CAPACITY] > 100U * format->units_per_percent)) ||
	    v[HES_BAT_VOLTAGE] < 2000000 || v[HES_BAT_VOLTAGE] > 6000000 ||
	    v[HES_BAT_TEMP] < -50 * scale || v[HES_BAT_TEMP] > 120 * scale ||
	    (int64_t)v[HES_BAT_CURRENT] < -max_current || (int64_t)v[HES_BAT_CURRENT] > max_current)
		return false;

	/* Check the sign before truncating sub-mA readings. USB state is irrelevant. */
	int32_t net_raw = v[HES_BAT_CURRENT];
	if (format->polarity == HES_NEGATIVE_CHARGES)
		net_raw = -net_raw;
	if ((status == HES_BAT_CHARGING && net_raw < 0) ||
	    ((status == HES_BAT_DISCHARGING || status == HES_BAT_NOT_CHARGING) && net_raw > 0))
		return false;

	*out = (struct hes_battery){
		.status = (enum hes_battery_status)status,
		.percent = honor ? poll->gauge.capacity_hundredths / 100U :
		           (uint32_t)v[HES_BAT_CAPACITY] / format->units_per_percent,
		.voltage_mv = (uint32_t)v[HES_BAT_VOLTAGE] / 1000U,
		.net_ma = net_raw / (int32_t)format->units_per_ma,
		.temp_deci_c = v[HES_BAT_TEMP] / (scale / 10)
	};
	return true;
}

bool hes_power_read_usb(const struct hes_power_poll *poll, struct hes_usb_input *out)
{
	const uint32_t required = FIELD_BIT(HES_USB_ONLINE) | FIELD_BIT(HES_USB_VOLTAGE) |
	                          FIELD_BIT(HES_USB_CURRENT);
	if (!poll || !out || (poll->valid & required) != required)
		return false;
	const int32_t online = poll->raw[HES_USB_ONLINE];
	const int32_t uv = poll->raw[HES_USB_VOLTAGE];
	const int32_t ua = poll->raw[HES_USB_CURRENT];
	if ((online != 0 && online != 1) || uv < 0 || uv > 50000000 || ua < 0 || ua > 30000000 ||
	    (!online && (uv || ua)) || (online && uv < 1000))
		return false;
	*out = (struct hes_usb_input){
		.online = online != 0,
		.voltage_mv = (uint32_t)uv / 1000U,
		.input_ma = (uint32_t)ua / 1000U
	};
	return true;
}

bool hes_tsens_status_address(uint32_t bank, uint32_t sensor, uint32_t *address)
{
	if (!address || bank >= HES_TSENS_BANK_COUNT || sensor >= hes_tsens_banks[bank].sensors)
		return false;
	*address = hes_tsens_banks[bank].tm_base + HES_TSENS_STATUS_OFFSET +
	           sensor * HES_TSENS_STATUS_STRIDE;
	return true;
}

bool hes_tsens_code_to_mc(uint32_t code, int32_t *mc)
{
	if (!mc)
		return false;
	*mc = INT32_MIN;
	if (code > HES_TSENS_CODE_MASK)
		return false;
	/* Signed 12-bit deci-C. Avoid right shifting a negative value. */
	const int32_t temp = ((int32_t)code - ((code & 0x800U) ? 4096 : 0)) * 100;
	if (temp < HES_TSENS_MIN_MC || temp > HES_TSENS_MAX_MC)
		return false;
	*mc = temp;
	return true;
}

bool hes_tsens_status_to_mc(uint32_t status, int32_t *mc)
{
	const uint32_t faults = HES_TSENS_MIN_STATUS | HES_TSENS_CRITICAL_STATUS |
	                        HES_TSENS_MAX_STATUS;
	if (!mc)
		return false;
	if (!(status & HES_TSENS_VALID) || (status & faults)) {
		*mc = INT32_MIN;
		return false;
	}
	return hes_tsens_code_to_mc(status & HES_TSENS_CODE_MASK, mc);
}

bool hes_tsens_hottest_mc(const uint32_t *statuses, size_t count, int32_t *mc)
{
	if (!mc)
		return false;
	*mc = INT32_MIN;
	if (!statuses || count != HES_TSENS_SENSOR_COUNT)
		return false;
	int32_t hottest = INT32_MIN;
	for (size_t i = 0; i < count; ++i) {
		int32_t temp;
		if (!hes_tsens_status_to_mc(statuses[i], &temp))
			return false;
		if (temp > hottest)
			hottest = temp;
	}
	*mc = hottest;
	return true;
}
