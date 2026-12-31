/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "HesFanProto.h"
#include "HesPowerProto.h"
#include "HesBatteryOcv.h"
#include "HesSleepProto.h"
#include "HesAdspBattProto.h"
#include "../package/BaldurArmCpu/ArmCpuSleep.h"

/* Keep older host link lines working when optional objects are omitted. */
#ifdef __GNUC__
#pragma weak hes_battery_ocv_percent
#pragma weak hes_battery_ocv_estimate
#pragma weak hes_sleep_keys_sample
#pragma weak hes_sleep_thermal_ok
#pragma weak hes_sleep_fan_prepare
#pragma weak hes_sleep_fan_restore
#pragma weak hes_sleep_ss3_ready
#pragma weak hes_adsp_batt_valid
#pragma weak hes_adsp_batt_decode
#endif

static void test_wire(void)
{
	/* Hand-written little-endian fixtures. Offsets differ in the two directions. */
	const uint8_t request[24] = {
		0x0a, 0x80, 0, 0,  1, 0, 0, 0,  0x30, 0, 0, 0,
		0, 0, 0, 0,        9, 0, 0, 0,  0, 0, 0, 0
	};
	const uint8_t reply[24] = {
		0x0a, 0x80, 0, 0,  1, 0, 0, 0,              0x30, 0, 0, 0,
		9, 0, 0, 0,        0x18, 0xfc, 0xff, 0xff,  0, 0, 0, 0
	};
	uint8_t storage[26];
	uint8_t *p = storage + 1;
	struct hes_power_poll poll = {0};
	enum hes_power_field field;
	uint32_t opcode;
	memset(storage, 0x55, sizeof(storage));
	assert(hes_power_encode_header(p, 12, 0x30));
	assert(!memcmp(p, request, 12) && p[12] == 0x55);
	assert(hes_power_decode_header(p, 12, &opcode) && opcode == 0x30);
	assert(!hes_power_encode_header(p, 12, 0x31));
	assert(!hes_power_encode_header(p, 12, 0x33));
	assert(!hes_power_encode_header(NULL, 12, 0x30));
	assert(!hes_power_decode_header(p, 12, NULL));
	assert(!hes_power_decode_header(NULL, 12, &opcode));
	for (size_t i = 0; i < 24; ++i) {
		if (i < 12) {
			assert(!hes_power_encode_header(p, i, 0x30));
			assert(!hes_power_decode_header(p, i, &opcode));
		}
		assert(!hes_power_encode_request(p, i, HES_BAT_CURRENT));
		assert(!hes_power_encode_response(p, i, HES_BAT_CURRENT, -1000, 0));
		assert(!hes_power_decode_request(request, i, &field));
		assert(!hes_power_decode_response(reply, i, HES_BAT_CURRENT, &poll));
	}
	assert(p[12] == 0x55);
	assert(hes_power_encode_request(p, 24, HES_BAT_CURRENT));
	assert(!memcmp(p, request, 24));
	assert(!hes_power_decode_request(p, 25, &field));
	assert(!hes_power_decode_request(p, 24, NULL));
	assert(!hes_power_decode_request(NULL, 24, &field));
	for (size_t i = 0; i < 24; ++i) {
		p[i] ^= 0x80;
		assert(!hes_power_decode_request(p, 24, &field));
		p[i] ^= 0x80;
	}
	assert(hes_power_encode_response(p, 24, HES_BAT_CURRENT, -1000, 0));
	assert(!memcmp(p, reply, 24));
	assert(storage[0] == 0x55 && storage[25] == 0x55);
	assert(!hes_power_decode_response(p, 25, HES_BAT_CURRENT, &poll));
	assert(!hes_power_decode_response(p, 24, HES_BAT_CURRENT, NULL));
	assert(!hes_power_decode_response(NULL, 24, HES_BAT_CURRENT, &poll));
	for (size_t i = 0; i < 24; ++i) {
		if (i >= 16 && i < 20)
			continue;
		assert(hes_power_decode_response(p, 24, HES_BAT_CURRENT, &poll));
		assert(poll.raw[HES_BAT_CURRENT] == -1000 && poll.valid != 0);
		p[i] ^= 0x80;
		assert(!hes_power_decode_response(p, 24, HES_BAT_CURRENT, &poll));
		assert(!poll.valid);
		p[i] ^= 0x80;
	}
	assert(!hes_power_encode_request(p, 24, HES_POWER_FIELDS));
	assert(!hes_power_encode_request(p, 24, (enum hes_power_field)-1));
	assert(!hes_power_encode_response(p, 24, HES_POWER_FIELDS, 0, 0));
	assert(!hes_power_decode_response(p, 24, HES_POWER_FIELDS, &poll));
	assert(!hes_power_decode_response(p, 24, (enum hes_power_field)-1, &poll));

	const uint8_t ids[] = {0, 2, 4, 7, 9, 12, 0, 1, 3};
	assert(sizeof(ids) == HES_POWER_FIELDS);
	for (unsigned i = 0; i < HES_POWER_FIELDS; ++i) {
		const enum hes_power_field f = (enum hes_power_field)i;
		assert(hes_power_encode_request(p, 24, f));
		assert(p[8] == (i < 6 ? 0x30 : 0x32) && p[16] == ids[i]);
		assert(hes_power_decode_request(p, 24, &field) && field == f);
		assert(hes_power_encode_response(p, 24, f, INT32_MIN, 0));
		assert(p[12] == ids[i]);
		for (unsigned j = 0; j < HES_POWER_FIELDS; ++j)
			assert(hes_power_decode_response(p, 24, (enum hes_power_field)j, &poll) == (i == j));
		assert(poll.raw[f] == INT32_MIN);
		assert(hes_power_encode_response(p, 24, f, 12, 1));
		assert(!hes_power_decode_response(p, 24, f, &poll));
		assert(!poll.valid);
	}
}

static void feed(struct hes_power_poll *poll, enum hes_power_field f, int32_t value)
{
	uint8_t buf[24];
	assert(hes_power_encode_response(buf, sizeof(buf), f, value, 0));
	assert(hes_power_decode_response(buf, sizeof(buf), f, poll));
}

static void test_power(void)
{
	struct hes_power_poll poll = {0};
	struct hes_battery_format fmt = {100, 100, 1000, HES_NEGATIVE_CHARGES};
	struct hes_battery bat = {0};
	struct hes_usb_input usb;
	assert(!hes_power_read_battery(&poll, &fmt, &bat));
	assert(!hes_power_read_usb(&poll, &usb));
	feed(&poll, HES_BAT_STATUS, HES_BAT_DISCHARGING);
	feed(&poll, HES_BAT_PRESENT, 1);
	feed(&poll, HES_BAT_VOLTAGE, 4407999);
	feed(&poll, HES_BAT_CURRENT, 845123);
	feed(&poll, HES_BAT_TEMP, -239);
	assert(!hes_power_read_battery(&poll, &fmt, &bat)); /* no invented capacity */
	feed(&poll, HES_BAT_CAPACITY, 7312);
	assert(hes_power_read_battery(&poll, &fmt, &bat));
	assert(bat.percent == 73 && bat.voltage_mv == 4407 && bat.temp_deci_c == -23);
	assert(bat.net_ma == -845 && bat.status == HES_BAT_DISCHARGING);

	/* A live USB input can coexist with a battery deficit. */
	feed(&poll, HES_USB_ONLINE, 1);
	feed(&poll, HES_USB_VOLTAGE, 4804000);
	feed(&poll, HES_USB_CURRENT, 494000);
	assert(hes_power_read_usb(&poll, &usb));
	assert(usb.online && usb.voltage_mv == 4804 && usb.input_ma == 494);
	assert(hes_power_read_battery(&poll, &fmt, &bat) && bat.net_ma == -845);
	for (unsigned i = 0; i < HES_POWER_FIELDS; ++i) {
		struct hes_power_poll partial = poll;
		partial.valid &= ~(1U << i);
		assert(hes_power_read_battery(&partial, &fmt, &bat) == (i >= HES_USB_ONLINE));
		assert(hes_power_read_usb(&partial, &usb) == (i < HES_USB_ONLINE));
	}
	const struct { enum hes_power_field field; int32_t value; } bad[] = {
		{HES_BAT_STATUS, 0}, {HES_BAT_STATUS, 5}, {HES_BAT_PRESENT, 0},
		{HES_BAT_CAPACITY, -1}, {HES_BAT_CAPACITY, 10001},
		{HES_BAT_VOLTAGE, 1999999}, {HES_BAT_VOLTAGE, 6000001},
		{HES_BAT_TEMP, -5001}, {HES_BAT_TEMP, 12001},
		{HES_BAT_CURRENT, INT32_MIN}, {HES_BAT_CURRENT, INT32_MAX},
		{HES_BAT_CURRENT, -1}, /* polarity conflict even below 1 mA */
		{HES_USB_CURRENT, -1}, {HES_USB_CURRENT, INT32_MAX},
		{HES_USB_VOLTAGE, -1}, {HES_USB_VOLTAGE, 0}, {HES_USB_VOLTAGE, INT32_MAX},
		{HES_USB_ONLINE, 2}, {HES_USB_ONLINE, 0}
	};
	for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); ++i) {
		struct hes_power_poll corrupt = poll;
		feed(&corrupt, bad[i].field, bad[i].value);
		const bool usb_bad = bad[i].field >= HES_USB_ONLINE;
		assert(hes_power_read_battery(&corrupt, &fmt, &bat) == usb_bad);
		assert(hes_power_read_usb(&corrupt, &usb) == !usb_bad);
	}

	feed(&poll, HES_BAT_STATUS, HES_BAT_CHARGING);
	assert(!hes_power_read_battery(&poll, &fmt, &bat));
	feed(&poll, HES_BAT_CURRENT, -1200000);
	feed(&poll, HES_USB_CURRENT, 0);
	assert(hes_power_read_battery(&poll, &fmt, &bat) && bat.net_ma == 1200);
	assert(hes_power_read_usb(&poll, &usb) && usb.online && usb.input_ma == 0);
	feed(&poll, HES_USB_ONLINE, 0);
	feed(&poll, HES_USB_VOLTAGE, 0);
	assert(hes_power_read_usb(&poll, &usb) && !usb.online);
	fmt.polarity = HES_CURRENT_UNVERIFIED;
	assert(!hes_power_read_battery(&poll, &fmt, &bat));
	fmt.polarity = HES_POSITIVE_CHARGES;
	assert(!hes_power_read_battery(&poll, &fmt, &bat));
	feed(&poll, HES_BAT_CURRENT, 2000000);
	assert(hes_power_read_battery(&poll, &fmt, &bat) && bat.net_ma == 2000);
	feed(&poll, HES_BAT_STATUS, HES_BAT_NOT_CHARGING);
	assert(!hes_power_read_battery(&poll, &fmt, &bat));
	feed(&poll, HES_BAT_CURRENT, 0);
	feed(&poll, HES_BAT_CAPACITY, 0);
	assert(hes_power_read_battery(&poll, &fmt, &bat) && bat.percent == 0 && bat.net_ma == 0);
	feed(&poll, HES_BAT_STATUS, HES_BAT_FULL);
	feed(&poll, HES_BAT_CAPACITY, 10000);
	assert(hes_power_read_battery(&poll, &fmt, &bat) && bat.percent == 100);
	fmt.units_per_percent = 1;
	assert(!hes_power_read_battery(&poll, &fmt, &bat));
	feed(&poll, HES_BAT_CAPACITY, 100);
	feed(&poll, HES_BAT_TEMP, 245);
	fmt.units_per_c = 10;
	assert(hes_power_read_battery(&poll, &fmt, &bat));
	assert(bat.percent == 100 && bat.status == HES_BAT_FULL && bat.temp_deci_c == 245);
	fmt.units_per_c = 0;
	assert(!hes_power_read_battery(&poll, &fmt, &bat));
	fmt.units_per_c = 10;
	fmt.units_per_percent = 0;
	assert(!hes_power_read_battery(&poll, &fmt, &bat));
	assert(!hes_power_read_battery(NULL, &fmt, &bat));
	assert(!hes_power_read_battery(&poll, NULL, &bat));
	assert(!hes_power_read_battery(&poll, &fmt, NULL));
	assert(!hes_power_read_usb(NULL, &usb) && !hes_power_read_usb(&poll, NULL));

	/* Live HES-W00: mA units, discharge positive, frozen 50% rejected. */
	struct hes_power_poll live = {0};
	struct hes_battery_format live_fmt = {100, 100, 1, HES_NEGATIVE_CHARGES};
	feed(&live, HES_BAT_CAPACITY, 5000);
	assert(hes_power_is_placeholder_gauge(&live));
	feed(&live, HES_BAT_STATUS, HES_BAT_CHARGING);
	feed(&live, HES_BAT_PRESENT, 1);
	feed(&live, HES_BAT_VOLTAGE, 4298000);
	feed(&live, HES_BAT_CURRENT, 1175);
	feed(&live, HES_BAT_TEMP, 2700);
	assert(hes_power_is_placeholder_gauge(&live));
	assert(!hes_power_read_battery(&live, &live_fmt, &bat));
	feed(&live, HES_BAT_STATUS, HES_BAT_DISCHARGING);
	assert(!hes_power_read_battery(&live, &live_fmt, &bat)); /* still placeholder */
	feed(&live, HES_BAT_TEMP, 2450);
	assert(hes_power_is_placeholder_gauge(&live));
	assert(!hes_power_read_battery(&live, &live_fmt, &bat));
	struct hes_power_poll partial_ph = live;
	partial_ph.valid &= ~(1U << HES_BAT_CAPACITY);
	assert(!hes_power_is_placeholder_gauge(&partial_ph));
	assert(!hes_power_is_placeholder_gauge(NULL));
	feed(&live, HES_BAT_CAPACITY, 9800);
	assert(!hes_power_is_placeholder_gauge(&live));
	assert(hes_power_read_battery(&live, &live_fmt, &bat));
	assert(bat.percent == 98 && bat.voltage_mv == 4298 && bat.net_ma == -1175 && bat.temp_deci_c == 245);
	live_fmt.units_per_ma = 0;
	assert(!hes_power_read_battery(&live, &live_fmt, &bat));
	live_fmt.units_per_ma = 10;
	assert(!hes_power_read_battery(&live, &live_fmt, &bat));
	live_fmt.units_per_ma = 100;
	assert(!hes_power_read_battery(&live, &live_fmt, &bat));
	live_fmt.units_per_ma = 1;
	feed(&live, HES_BAT_CURRENT, 30001);
	assert(!hes_power_read_battery(&live, &live_fmt, &bat));
}

static void test_ocv(void)
{
	assert(hes_battery_ocv_percent(0) == 0 && hes_battery_ocv_percent(3400) == 0);
	assert(hes_battery_ocv_percent(3900) == 50 && hes_battery_ocv_percent(3940) == 55);
	assert(hes_battery_ocv_percent(4410) == 95 && hes_battery_ocv_percent(4480) == 100);
	assert(hes_battery_ocv_percent(UINT32_MAX) == 100);
	for (unsigned mv = 3300; mv < 4600; ++mv)
		assert(hes_battery_ocv_percent(mv) <= hes_battery_ocv_percent(mv + 1));

	struct hes_battery_ocv s = {0};
	struct hes_battery bat = {0};
	struct hes_power_poll p = {0};
	feed(&p, HES_BAT_STATUS, HES_BAT_CHARGING);
	feed(&p, HES_BAT_PRESENT, 1);
	feed(&p, HES_BAT_CAPACITY, 5000);

	/* Boot #5: live pack temperature and a 33 milliohm load step. */
	feed(&p, HES_BAT_TEMP, 3100);
	feed(&p, HES_BAT_VOLTAGE, 3875000);
	feed(&p, HES_BAT_CURRENT, 1439);
	assert(hes_power_is_placeholder_gauge(&p));
	assert(hes_battery_ocv_estimate(&s, &p, 417, &bat));
	assert(s.ema_uv == 3875000 + 1439 * 33 && bat.percent == 53 && bat.temp_deci_c == 310);
	s = (struct hes_battery_ocv){0};
	feed(&p, HES_BAT_VOLTAGE, 3915000);
	feed(&p, HES_BAT_CURRENT, 214);
	p.valid &= ~(1U << HES_BAT_TEMP);
	assert(hes_battery_ocv_estimate(&s, &p, 417, &bat));
	assert(s.ema_uv == 3915000 + 214 * 33 && bat.percent == 53 && bat.temp_deci_c == 417);
	const struct { int32_t raw, expected_dc; } temps[] = {
		{-2001, 417}, {-2000, -200}, {2701, 270}, {8500, 850}, {8501, 417}
	};
	for (size_t i = 0; i < sizeof(temps) / sizeof(temps[0]); ++i) {
		feed(&p, HES_BAT_TEMP, temps[i].raw);
		assert(hes_battery_ocv_estimate(&s, &p, 417, &bat));
		assert(bat.temp_deci_c == temps[i].expected_dc);
	}

	s = (struct hes_battery_ocv){0};
	feed(&p, HES_BAT_TEMP, 2700);
	feed(&p, HES_BAT_VOLTAGE, 4298000);
	feed(&p, HES_BAT_CURRENT, 1175);
	assert(hes_battery_ocv_estimate(&s, &p, 417, &bat));
	assert(bat.voltage_mv == 4298 && bat.net_ma == -1175 && bat.temp_deci_c == 417);
	assert(bat.status == HES_BAT_DISCHARGING && bat.percent == 90 && s.ema_uv == 4336775);
	for (unsigned i = 0; i < HES_USB_ONLINE; ++i) {
		if (i == HES_BAT_TEMP)
			continue;
		struct hes_power_poll partial = p;
		partial.valid &= ~(1U << i);
		assert(!hes_battery_ocv_estimate(&s, &partial, 400, &bat));
	}
	const struct { enum hes_power_field field; int32_t value; } bad[] = {
		{HES_BAT_STATUS, 0}, {HES_BAT_PRESENT, 0}, {HES_BAT_CAPACITY, 4999},
		{HES_BAT_VOLTAGE, 3399999}, {HES_BAT_VOLTAGE, 4530001},
		{HES_BAT_CURRENT, INT32_MIN}, {HES_BAT_CURRENT, 30001}
	};
	for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); ++i) {
		struct hes_power_poll invalid = p;
		invalid.raw[bad[i].field] = bad[i].value;
		assert(!hes_battery_ocv_estimate(&s, &invalid, 400, &bat));
	}
	assert(!hes_battery_ocv_estimate(&s, &p, -1000, &bat));
	assert(!hes_battery_ocv_estimate(&s, &p, 1201, &bat));
	assert(!hes_battery_ocv_estimate(NULL, &p, 400, &bat));
	assert(!hes_battery_ocv_estimate(&s, NULL, 400, &bat));
	assert(!hes_battery_ocv_estimate(&s, &p, 400, NULL));
	assert(s.ema_uv == 4336775 && s.percent == 90 && bat.temp_deci_c == 417);

	for (unsigned i = 0; i < 32; ++i) {
		feed(&p, HES_BAT_VOLTAGE, i % 2 ? 4288000 : 4335000);
		feed(&p, HES_BAT_CURRENT, i % 2 ? 1284 : 202);
		assert(hes_battery_ocv_estimate(&s, &p, 420, &bat) && bat.percent == 90);
	}
	feed(&p, HES_BAT_VOLTAGE, 3933000);
	feed(&p, HES_BAT_CURRENT, -1000);
	for (unsigned i = 0; i < 128; ++i)
		assert(hes_battery_ocv_estimate(&s, &p, 390, &bat));
	assert(bat.net_ma == 1000 && bat.status == HES_BAT_CHARGING && bat.percent == 50);
	assert(s.ema_uv >= 3900000 && s.ema_uv <= 3900004);
	/* Repeated samples just over 50.5% must not toggle the display. */
	feed(&p, HES_BAT_VOLTAGE, 3938000);
	for (unsigned i = 0; i < 80; ++i)
		assert(hes_battery_ocv_estimate(&s, &p, 390, &bat) && bat.percent == 50);
	s = (struct hes_battery_ocv){0};
	feed(&p, HES_BAT_CURRENT, -30000);
	assert(hes_battery_ocv_estimate(&s, &p, 390, &bat) && s.ema_uv == 3738000);
	s = (struct hes_battery_ocv){0};
	feed(&p, HES_BAT_VOLTAGE, 3400000);
	assert(hes_battery_ocv_estimate(&s, &p, 390, &bat) && bat.percent == 0);
	s = (struct hes_battery_ocv){0};
	feed(&p, HES_BAT_VOLTAGE, 4530000);
	feed(&p, HES_BAT_CURRENT, 30000);
	assert(hes_battery_ocv_estimate(&s, &p, 390, &bat) && bat.percent == 100);
	puts("HES-W00 OCV tests passed");
}

static void test_sleep_keys(void)
{
	struct hes_sleep_keys keys = {0};
	const uint32_t both = HES_SLEEP_WAKE_POWER | HES_SLEEP_WAKE_VOL_UP;
	assert(!hes_sleep_keys_sample(NULL, 1, true, 1, 0));
	/* Both buttons already down. Neither a long hold nor a one-sample
	 * release can cause a wake. Ignore unrelated PON and GPIO bits. */
	for (unsigned i = 0; i < 1024; ++i)
		assert(!hes_sleep_keys_sample(&keys, 0xc0, true, 0x80, 0x02));
	assert(!hes_sleep_keys_sample(&keys, 0x40, true, 0x80, 0x03));
	assert(!hes_sleep_keys_sample(&keys, 0x80, true, 0x80, 0));
	assert(!hes_sleep_keys_sample(&keys, 0x80, true, 0x80, 0));
	for (unsigned i = 0; i < 2; ++i)
		assert(!hes_sleep_keys_sample(&keys, 0x41, true, 0x80, 1));
	assert(!hes_sleep_keys_sample(&keys, 0x80, true, 0x80, 0));
	assert(hes_sleep_keys_sample(&keys, 0xc0, true, 0x80, 2) == both);
	assert(!hes_sleep_keys_sample(&keys, 0x80, true, 0x80, 0));

	/* A failed PON read interrupts a power press, but Vol+ can still wake. */
	keys = (struct hes_sleep_keys){0};
	assert(!hes_sleep_keys_sample(&keys, 0, true, 1, 1));
	assert(!hes_sleep_keys_sample(&keys, 1, true, 1, 0));
	assert(hes_sleep_keys_sample(&keys, 0, false, 1, 0) == HES_SLEEP_WAKE_VOL_UP);
	assert(!hes_sleep_keys_sample(&keys, 1, true, 1, 1));
	assert(!hes_sleep_keys_sample(&keys, 0, true, 1, 1));
	assert(!hes_sleep_keys_sample(&keys, 1, true, 1, 0));
	assert(hes_sleep_keys_sample(&keys, 1, true, 1, 1) == HES_SLEEP_WAKE_POWER);
	assert(!hes_sleep_keys_sample(&keys, 1, true, 1, 0));
	assert(hes_sleep_keys_sample(&keys, 1, true, 1, 0) == HES_SLEEP_WAKE_VOL_UP);

	/* Unknown entry level must seed on the first good read. Missing
	 * samples do not re-arm a held key. */
	keys = (struct hes_sleep_keys){0};
	assert(!hes_sleep_keys_sample(&keys, 0, false, 1, 1));
	for (unsigned i = 0; i < 2; ++i) {
		assert(!hes_sleep_keys_sample(&keys, 1, true, 1, 1));
		assert(!hes_sleep_keys_sample(&keys, 1, true, 1, 1));
		assert(!hes_sleep_keys_sample(&keys, 0, false, 1, 1));
		assert(!hes_sleep_keys_sample(&keys, 0, false, 1, 1));
	}
}

static void test_sleep_policy(void)
{
	assert(hes_sleep_thermal_ok(-400, false) && hes_sleep_thermal_ok(749, false));
	assert(!hes_sleep_thermal_ok(350, true));
	const int32_t unsafe[] = { INT32_MIN, -1000, -401, 750, 751, 1500, INT32_MAX };
	struct hes_sleep_fan state = {0};
	struct hes_sleep_fan_target target = { 61, true };
	for (size_t i = 0; i < sizeof(unsafe) / sizeof(unsafe[0]); ++i) {
		assert(!hes_sleep_thermal_ok(unsafe[i], false));
		assert(!hes_sleep_fan_prepare(&state, &target, unsafe[i], false));
		assert(!state.parked && target.enabled && target.duty_pct == 61);
	}
	assert(!hes_sleep_fan_prepare(&state, &target, 420, true));
	assert(!hes_sleep_fan_prepare(NULL, &target, 420, false));
	assert(!hes_sleep_fan_prepare(&state, NULL, 420, false));
	assert(!hes_sleep_fan_restore(&state, &target));
	assert(hes_sleep_fan_prepare(&state, &target, 749, false));
	assert(state.parked && !target.enabled && !target.duty_pct);
	assert(!hes_sleep_fan_prepare(&state, &target, 420, false));
	assert(!hes_sleep_fan_restore(&state, NULL));
	assert(!hes_sleep_thermal_ok(750, false)); /* wake */
	assert(hes_sleep_fan_restore(&state, &target));
	assert(!state.parked && target.enabled && target.duty_pct == 61);
	assert(!hes_sleep_fan_restore(&state, &target) && target.duty_pct == 61);

	target = (struct hes_sleep_fan_target){ 20, false };
	assert(hes_sleep_fan_prepare(&state, &target, 420, false));
	assert(!target.enabled && !target.duty_pct);
	assert(hes_sleep_fan_restore(&state, &target));
	assert(!target.enabled && target.duty_pct == 20);
	target.duty_pct = 19;
	assert(!hes_sleep_fan_prepare(&state, &target, 420, false));
	target.duty_pct = 101;
	assert(!hes_sleep_fan_prepare(&state, &target, 420, false));
	for (unsigned i = 0; i < 2; ++i) {
		target = (struct hes_sleep_fan_target){ 0, i != 0 };
		assert(hes_sleep_fan_prepare(&state, &target, 420, false));
		state.saved.duty_pct = UINT32_MAX;
		assert(!hes_sleep_fan_restore(&state, &target));
		assert(!state.parked && target.enabled == (i != 0));
		assert(target.duty_pct == (i ? HES_FAN_FALLBACK_PCT : 0));
	}

	assert(HES_SLEEP_KAANAPALI_SS3 == ARMCPU_KAANAPALI_SS3);
	assert(hes_sleep_ss3_ready(0x0200c354U, 0, 12, false, 0));
	/* Compare all combinations of the five readiness gates with ArmCpu. */
	for (unsigned i = 0; i < 32; ++i) {
		uint32_t psci = (i & 1) ? 0 : HES_SLEEP_KAANAPALI_SS3;
		int32_t osi = (i & 2) ? -1 : 0;
		uint64_t deadline = (i & 4) ? UINT64_MAX : UINT64_MAX - 1;
		bool tick = (i & 8) != 0;
		uint32_t failures = (i & 16) ? 1 : 0;
		bool ready = hes_sleep_ss3_ready(psci, osi, deadline, tick, failures);
		assert(ready == (i == 0));
		assert(ready == armcpu_sleep_ss3_ready(psci, osi, deadline, tick, failures));
	}
	assert(!hes_sleep_ss3_ready(HES_SLEEP_KAANAPALI_SS3, 1, 0, false, 0));
	puts("HES-W00 sleep policy tests passed");
}

static void put_adsp_word(uint8_t *p, int32_t value)
{
	for (unsigned i = 0; i < 4; ++i)
		p[i] = (uint8_t)((uint32_t)value >> (8U * i));
}

static void test_adsp_batt(void)
{
	/* Hand-encoded LE record with signed temperature/current and a high
	 * timestamp word. Decode at an unaligned address. */
	const uint8_t record[] = {
		85, 0, 0, 0,           0x97, 0xff, 0xff, 0xff,
		0x50, 0x1f, 0x45, 0,   0x79, 0x29, 0xed, 0xff,
		0x40, 0, 0, 0,         1, 0, 0, 0
	};
	const uint64_t now = UINT64_C(0x100000040);
	const size_t n = sizeof(record);
	uint8_t buffer[HES_ADSP_BATT_FRAME_BYTES + 2] = {0};
	uint8_t *p = buffer + 1;
	assert(n == HES_ADSP_BATT_FRAME_BYTES);
	struct hes_adsp_batt sample = {0};
	assert(!hes_adsp_batt_decode(p, n, now, &sample)); /* all zero */
	memcpy(p, record, n);
	assert(hes_adsp_batt_decode(p, n, now, &sample));
	assert(sample.capacity == 85 && sample.temp_dc == -105 && sample.voltage_uv == 4530000);
	assert(sample.current_ua == -1234567 && sample.sampled_ms == now);
	assert(hes_adsp_batt_valid(&sample, now + 14999));
	assert(!hes_adsp_batt_valid(NULL, now));
	const struct hes_adsp_batt saved = sample;
	assert(!hes_adsp_batt_decode(NULL, n, now, &sample));
	assert(!hes_adsp_batt_decode(p, n, now, NULL));
	for (size_t i = 0; i < n; ++i)
		assert(!hes_adsp_batt_decode(p, i, now, &sample));
	assert(!hes_adsp_batt_decode(p, n + 1, now, &sample));
	assert(!hes_adsp_batt_decode(p, SIZE_MAX, now, &sample));
	assert(!hes_adsp_batt_decode(p, n, now - 1, &sample));
	assert(!hes_adsp_batt_decode(p, n, now + 15000, &sample));
	assert(!hes_adsp_batt_decode(p, n, UINT64_MAX, &sample));
	memset(p + 16, 0, 8);
	assert(!hes_adsp_batt_decode(p, n, 10, &sample));

	const struct { unsigned offset; int32_t value; } bad[] = {
		{0, -1}, {0, 101}, {0, INT32_MAX}, {4, -201}, {4, 851},
		{8, 0}, {8, 2499999}, {8, 4650001}, {8, INT32_MIN},
		{12, -30000001}, {12, 30000001}, {12, INT32_MIN}, {12, INT32_MAX}
	};
	for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); ++i) {
		memcpy(p, record, n);
		put_adsp_word(p + bad[i].offset, bad[i].value);
		assert(!hes_adsp_batt_decode(p, n, now, &sample));
	}
	memcpy(p, record, n);
	put_adsp_word(p, 5000);
	put_adsp_word(p + 4, 2700);
	assert(!hes_adsp_batt_decode(p, n, now, &sample));
	put_adsp_word(p, 50);
	put_adsp_word(p + 4, 270);
	assert(!hes_adsp_batt_decode(p, n, now, &sample));
	assert(!memcmp(&sample, &saved, sizeof(saved)));
	put_adsp_word(p + 4, 271);
	put_adsp_word(p + 12, 0);
	assert(hes_adsp_batt_decode(p, n, now, &sample) && sample.current_ua == 0);
	for (unsigned i = 0; i < 2; ++i) {
		put_adsp_word(p, i ? 100 : 0);
		put_adsp_word(p + 4, i ? 850 : -200);
		put_adsp_word(p + 8, i ? 4650000 : 2500000);
		put_adsp_word(p + 12, i ? 30000000 : -30000000);
		assert(hes_adsp_batt_decode(p, n, now, &sample));
		assert(sample.current_ua == (i ? 30000000 : -30000000));
	}
	puts("HES-W00 ADSP battery tests passed");
}

static void test_tsens(void)
{
	const uint32_t counts[] = {5, 12, 7, 4, 8, 12, 7};
	uint32_t address, sweep[HES_TSENS_SENSOR_COUNT];
	size_t total = 0;
	for (uint32_t b = 0; b < HES_TSENS_BANK_COUNT; ++b) {
		assert(hes_tsens_banks[b].srot_base == 0x0c222000U + 4096U * b);
		for (uint32_t s = 0; s < counts[b]; ++s) {
			assert(hes_tsens_status_address(b, s, &address));
			assert(address == 0x0c2290a0U + 4096U * b + 4U * s);
			assert(total < HES_TSENS_SENSOR_COUNT);
			sweep[total++] = (1U << 21) | 250U;
		}
		assert(!hes_tsens_status_address(b, counts[b], &address));
	}
	assert(total == 55 && total == HES_TSENS_SENSOR_COUNT);
	assert(!hes_tsens_status_address(7, 0, &address));
	assert(!hes_tsens_status_address(0, UINT32_MAX, &address));
	assert(!hes_tsens_status_address(0, 0, NULL));

	int32_t mc;
	for (int32_t deci = -2048; deci < 2048; ++deci) {
		const uint32_t raw = (uint32_t)deci & 4095U;
		const bool plausible = deci >= -400 && deci <= 1500;
		assert(hes_tsens_code_to_mc(raw, &mc) == plausible);
		assert(mc == (plausible ? deci * 100 : INT32_MIN));
		assert(hes_tsens_status_to_mc((1U << 21) | raw, &mc) == plausible);
		assert(mc == (plausible ? deci * 100 : INT32_MIN));
		assert(!hes_tsens_status_to_mc(raw, &mc) && mc == INT32_MIN);
	}
	assert(!hes_tsens_code_to_mc(4096, &mc));
	assert(!hes_tsens_code_to_mc(0, NULL));
	assert(!hes_tsens_status_to_mc(UINT32_MAX, &mc));
	assert(!hes_tsens_status_to_mc(HES_TSENS_VALID | HES_TSENS_MIN_STATUS, &mc));
	assert(!hes_tsens_status_to_mc(HES_TSENS_VALID | HES_TSENS_CRITICAL_STATUS, &mc));
	assert(!hes_tsens_status_to_mc(HES_TSENS_VALID | HES_TSENS_MAX_STATUS, &mc));
	assert(!hes_tsens_status_to_mc(0, NULL));
	assert(!hes_tsens_hottest_mc(NULL, total, &mc));
	assert(!hes_tsens_hottest_mc(sweep, total - 1, &mc));
	assert(!hes_tsens_hottest_mc(sweep, total + 1, &mc));
	assert(!hes_tsens_hottest_mc(sweep, total, NULL));
	for (size_t i = 0; i < total; ++i) {
		sweep[i] = HES_TSENS_VALID | 833U;
		assert(hes_tsens_hottest_mc(sweep, total, &mc) && mc == 83300);
		sweep[i] = 0;
		assert(!hes_tsens_hottest_mc(sweep, total, &mc) && mc == INT32_MIN);
		sweep[i] = HES_TSENS_VALID | 250U;
	}
}

/* Synthetic feedback. Three pulses per revolution is a test input only. */
static const struct hes_fan_tach spinning = { 350, 1000, 3, 2000 };

static uint32_t step(struct hes_fan_state *state, int32_t mc)
{
	const struct hes_fan_thermal sample = { HES_FAN_SENSOR_OK, mc, 2000 };
	const uint32_t duty = hes_fan_step(state, 2000, &sample, &spinning);
	assert(duty == state->duty_pct);
	assert(!duty || (duty >= HES_FAN_PWM_MIN_PCT && duty <= HES_FAN_PWM_MAX_PCT));
	return duty;
}

static void test_curve(void)
{
	assert(hes_fan_clamp_pwm(INT32_MIN) == 20);
	assert(hes_fan_clamp_pwm(0) == 20 && hes_fan_clamp_pwm(19) == 20);
	assert(hes_fan_clamp_pwm(20) == 20 && hes_fan_clamp_pwm(71) == 71);
	assert(hes_fan_clamp_pwm(100) == 100 && hes_fan_clamp_pwm(INT32_MAX) == 100);
	struct hes_fan_state state = {0};
	assert(step(&state, 44999) == 0 && state.tach_status == HES_FAN_TACH_IDLE);
	assert(step(&state, 45000) == 20);
	assert(step(&state, 44999) == 20 && state.tach_status == HES_FAN_TACH_OK);
	assert(step(&state, 60000) == 60);
	assert(step(&state, 75000) == 100);
	assert(step(&state, 40001) == 20);
	assert(step(&state, 40000) == 0);
	assert(step(&state, 43000) == 0);

	/* Check every millidegree on both sides of the hysteresis latch. */
	uint32_t previous = 0;
	for (int32_t mc = HES_TSENS_MIN_MC; mc <= HES_TSENS_MAX_MC; ++mc) {
		const uint32_t duty = step(&state, mc);
		assert(!state.thermal_fault && duty >= previous);
		assert((duty != 0) == (mc >= HES_FAN_ON_MC));
		if (mc >= HES_FAN_FULL_MC)
			assert(duty == 100);
		previous = duty;
	}
	for (int32_t mc = HES_TSENS_MAX_MC; mc >= HES_TSENS_MIN_MC; --mc) {
		const uint32_t duty = step(&state, mc);
		assert(!state.thermal_fault && duty <= previous);
		assert((duty != 0) == (mc > HES_FAN_OFF_MC));
		previous = duty;
	}
}

static void test_thermal_faults(void)
{
	const struct hes_fan_thermal faults[] = {
		{0}, {HES_FAN_SENSOR_ERROR, 20000, 2000},
		{HES_FAN_SENSOR_INVALID, 20000, 2000},
		{HES_FAN_SENSOR_OK, INT32_MIN, 2000}, {HES_FAN_SENSOR_OK, INT32_MAX, 2000},
		{HES_FAN_SENSOR_OK, -40001, 2000}, {HES_FAN_SENSOR_OK, 150001, 2000},
		{HES_FAN_SENSOR_OK, 20000, 1000}, {HES_FAN_SENSOR_OK, 20000, 2001},
		{HES_FAN_SENSOR_OK, 20000, UINT64_MAX}
	};
	assert(hes_fan_step(NULL, 0, NULL, NULL) == 100);
	struct hes_fan_state state = {0};
	assert(hes_fan_step(&state, 2000, NULL, NULL) == 100 && state.thermal_fault);
	for (size_t i = 0; i < sizeof(faults) / sizeof(faults[0]); ++i) {
		for (unsigned running = 0; running < 2; ++running) {
			state = (struct hes_fan_state){0};
			if (running)
				assert(step(&state, 85000) == 100);
			assert(hes_fan_step(&state, 2000, &faults[i], &spinning) == 100);
			assert(state.thermal_fault);
			assert(step(&state, 41000) == 20 && !state.thermal_fault);
			assert(step(&state, 39000) == 0);
		}
	}
	const struct hes_fan_thermal old = { HES_FAN_SENSOR_OK, 20000, 1001 };
	assert(hes_fan_step(&state, 2000, &old, NULL) == 0);
	assert(hes_fan_step(&state, 2001, &old, NULL) == 100 && state.thermal_fault);
	assert(hes_fan_step(&state, UINT64_MAX, &old, NULL) == 100 && state.thermal_fault);
}

static void test_tach(void)
{
	uint32_t rpm;
	assert(!hes_fan_rpm(1, 0, 2, &rpm) && !hes_fan_rpm(1, 1, 0, &rpm));
	assert(!hes_fan_rpm(1, 1, 1, NULL));
	assert(hes_fan_rpm(0, 100, 2, &rpm) && rpm == 0);
	assert(hes_fan_rpm(100, 250, 2, &rpm) && rpm == 12000);
	assert(!hes_fan_rpm(UINT32_MAX, 1, 1, &rpm));
	assert(hes_fan_rpm(UINT32_MAX, 60000, 1, &rpm) && rpm == UINT32_MAX);
	assert(hes_fan_rpm(UINT32_MAX, UINT32_MAX, UINT32_MAX, &rpm) && rpm == 0);

	struct hes_fan_state state = {0};
	const struct hes_fan_thermal cold = { HES_FAN_SENSOR_OK, 20000, 2000 };
	assert(step(&state, 50000) > 0);
	assert(hes_fan_step(&state, 2000, &cold, NULL) == 100);
	assert(state.tach_status == HES_FAN_TACH_FAULT && !state.thermal_fault);
	const struct hes_fan_tach bad[] = {
		{1, 0, 2, 2000}, {1, 500, 0, 2000}, {UINT32_MAX, 1, 1, 2000},
		{1001, 1000, 3, 2000}, {350, 1000, 3, 1000}, {350, 1000, 3, 2001},
		{350, 1001, 3, 2000}
	};
	for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); ++i) {
		assert(hes_fan_step(&state, 2000, &cold, &bad[i]) == 100);
		assert(state.tach_status == HES_FAN_TACH_FAULT);
	}
	struct hes_fan_tach tach = spinning;
	tach.pulses = 0;
	assert(hes_fan_step(&state, 2000, &cold, &tach) == 100);
	assert(state.tach_status == HES_FAN_TACH_STALL && state.rpm == 0);
	tach.pulses = 264;
	assert(hes_fan_step(&state, 2000, &cold, &tach) == 100);
	assert(state.tach_status == HES_FAN_TACH_STALL && state.rpm == 5280);
	tach.pulses = 265;
	assert(hes_fan_step(&state, 2000, &cold, &tach) == 0);
	assert(state.tach_status == HES_FAN_TACH_OK && state.rpm == 5300);
	assert(step(&state, 90000) == 100);
	tach.pulses = 1000;
	assert(hes_fan_step(&state, 2000, &cold, &tach) == 0);
	assert(state.tach_status == HES_FAN_TACH_OK && state.rpm == 20000);
}

#ifdef HES_TEST_SOCCP
#include "HesSoccpGlink.h"

static void test_soccp(void)
{
	static uint32_t ram[HES_SMEM_BYTES / 4];
	uint32_t ipcc[4] = {0}, lock = 0;
	uint32_t *toc = ram + (HES_SMEM_BYTES - 4096) / 4;
	uint32_t *p = ram + 1024;
	struct hes_power_poll out;
	assert(!hes_soccp_init(ram, sizeof(ram), ipcc, &lock));
	toc[0] = 0x434f5424;
	toc[1] = toc[2] = 1;
	toc[8] = 4096;
	toc[9] = p[2] = p[4] = 32768;
	toc[11] = p[1] = 19U << 16;
	p[0] = 0x54525024;
	p[3] = 32 + 16 + 1024;
	p[8] = (480U << 16) | 0xa5a5;
	p[9] = 1024;
	uint32_t *rx = p + 12, *desc = rx + 256 + 4, *tx = desc + 8 + 4;
	assert(hes_soccp_init(ram, sizeof(ram), ipcc, &lock) && !lock);
	assert(hes_soccp_poll(0, &out) == HES_SOCCP_WAIT);
	assert(ipcc[3] == 13U << 16 && tx[0] == 1U << 16);
	const uint32_t cid = 7U << 16;
	rx[0] = (1U << 16) | 1;
	rx[1] = 1;
	rx[2] = cid | 2;
	rx[3] = sizeof(HES_PMIC_GLINK_CHANNEL);
	memcpy(rx + 4, HES_PMIC_GLINK_CHANNEL, sizeof(HES_PMIC_GLINK_CHANNEL));
	desc[3] = 40;
	assert(hes_soccp_poll(1, &out) == HES_SOCCP_WAIT);
	assert(!memcmp(tx + 6, HES_PMIC_GLINK_CHANNEL, sizeof(HES_PMIC_GLINK_CHANNEL)));
	rx[10] = (1U << 16) | 4;
	rx[12] = cid | 5;
	rx[13] = 1;
	rx[14] = 64;
	rx[15] = 23;
	desc[3] = 64;
	assert(hes_soccp_poll(2, &out) == HES_SOCCP_READY);
	for (unsigned i = 0; i < 10; ++i) {
		const uint32_t head = desc[1];
		enum hes_power_field field;
		assert(hes_power_decode_request((uint8_t *)tx + head - 24, 24, &field));
		assert(hes_soccp_poll(3 + 2 * i, &out) == HES_SOCCP_READY && desc[1] == head);
		desc[0] = head;
		uint32_t *msg = rx + desc[3] / 4;
		msg[0] = cid | 14;
		msg[1] = 23;
		msg[2] = cid | 9;
		msg[3] = 1;
		msg[4] = 24;
		assert(hes_power_encode_response((uint8_t *)(msg + 6), 24, field, 1, 0));
		desc[3] += 48;
		assert(hes_soccp_poll(4 + 2 * i, &out) == (i == 9 ? HES_SOCCP_SAMPLE : HES_SOCCP_READY));
	}
	assert(out.valid == (1U << HES_POWER_FIELDS) - 1);
	assert(hes_soccp_poll(11000, &out) == HES_SOCCP_READY && !out.valid);
	assert(hes_soccp_poll(13000, &out) == HES_SOCCP_LOST && !out.valid);
	assert((tx[desc[1] / 4 - 2] & 0xffff) == 3);
	desc[3] = 1024;
	assert(hes_soccp_poll(13001, &out) == HES_SOCCP_ERROR);
}

struct aux_client_log {
	unsigned up_calls;
	unsigned down_calls;
	unsigned rx_calls;
	uint32_t last_len;
	uint8_t last_pkt[HES_SOCCP_MAX_PACKET];
};

static void aux_on_state(void *ctx, bool up)
{
	struct aux_client_log *log = ctx;
	if (up)
		++log->up_calls;
	else
		++log->down_calls;
}

static void aux_on_rx(void *ctx, const uint8_t *data, uint32_t len)
{
	struct aux_client_log *log = ctx;
	++log->rx_calls;
	log->last_len = len;
	if (len <= sizeof(log->last_pkt))
		memcpy(log->last_pkt, data, len);
}

static void test_soccp_mux(void)
{
	static uint32_t ram[HES_SMEM_BYTES / 4];
	memset(ram, 0, sizeof(ram));
	uint32_t ipcc[4] = {0}, lock = 0;
	uint32_t *toc = ram + (HES_SMEM_BYTES - 4096) / 4;
	uint32_t *p = ram + 1024;
	struct hes_power_poll out;
	struct aux_client_log aux = {0};

	toc[0] = 0x434f5424;
	toc[1] = toc[2] = 1;
	toc[8] = 4096;
	toc[9] = p[2] = p[4] = 32768;
	toc[11] = p[1] = 19U << 16;
	p[0] = 0x54525024;
	p[3] = 32 + 16 + 2048;
	p[8] = (480U << 16) | 0xa5a5;
	p[9] = 2048;
	uint32_t *rx = p + 12, *desc = rx + 512 + 4, *tx = desc + 8 + 4;

	assert(hes_soccp_init(ram, sizeof(ram), ipcc, &lock));
	hes_soccp_set_battmgr_enabled(false);
	assert(!hes_soccp_set_client(0, aux_on_state, aux_on_rx, &aux));
	assert(!hes_soccp_set_client(HES_BATTMGR_OWNER, aux_on_state, aux_on_rx, &aux));
	assert(hes_soccp_set_client(32779U, aux_on_state, aux_on_rx, &aux));
	assert(!hes_soccp_is_up());
	assert(hes_soccp_send_raw((const uint8_t[12]){0}, 12) == -1);

	/* Bring up GLINK channel with only a small 64B remote intent first. */
	assert(hes_soccp_poll(0, &out) == HES_SOCCP_WAIT);
	const uint32_t cid = 9U << 16;
	rx[0] = (1U << 16) | 1;
	rx[1] = 1;
	rx[2] = cid | 2;
	rx[3] = sizeof(HES_PMIC_GLINK_CHANNEL);
	memcpy(rx + 4, HES_PMIC_GLINK_CHANNEL, sizeof(HES_PMIC_GLINK_CHANNEL));
	desc[3] = 40;
	assert(hes_soccp_poll(1, &out) == HES_SOCCP_WAIT);
	rx[10] = (1U << 16) | 4;
	rx[12] = cid | 5;
	rx[13] = 1;
	rx[14] = 64;
	rx[15] = 41;
	desc[3] = 64;
	assert(hes_soccp_poll(2, &out) == HES_SOCCP_READY);
	assert(hes_soccp_is_up() && aux.up_calls == 1 && aux.down_calls == 0);
	const uint32_t tx_after_up = desc[1];
	/* BATTMGR disabled: no GET frame queued even after due time. */
	assert(hes_soccp_poll(20000, &out) == HES_SOCCP_READY && desc[1] == tx_after_up);

	/* Oversize raw send fails closed. */
	uint8_t ucsi_tx[544] = {0};
	ucsi_tx[0] = 0x0b; ucsi_tx[1] = 0x80; /* 32779 LE */
	assert(hes_soccp_send_raw(ucsi_tx, 641) == -1);
	/* Needs 544B intent but only 64B exists -> -2 and emits INTENT_REQ. */
	assert(hes_soccp_send_raw(ucsi_tx, 544) == -2);
	assert((tx[tx_after_up / 4] & 0xffff) == 7 && tx[tx_after_up / 4 + 1] == 544);
	desc[0] = desc[1];

	/* Remote advertises a 544B intent id=42; send now succeeds. */
	uint32_t rpos = desc[3];
	rx[rpos / 4] = cid | 5;
	rx[rpos / 4 + 1] = 1;
	rx[rpos / 4 + 2] = 544;
	rx[rpos / 4 + 3] = 42;
	desc[3] = rpos + 16;
	assert(hes_soccp_poll(20001, &out) == HES_SOCCP_READY);
	assert(hes_soccp_send_raw(ucsi_tx, 544) == 0);
	const uint32_t tx_off = desc[1] / 4 - (16 + 544) / 4;
	const uint32_t last_tx_hdr = tx[tx_off];
	assert((last_tx_hdr & 0xffff) == 9);
	assert(tx[tx_off + 1] == 42);
	assert(tx[tx_off + 2] == 544);
	assert(tx[tx_off + 3] == 0);

	/* Deliver a 544B UCSI packet split across DATA (200B) + CONT (344B). */
	uint8_t ucsi_rx[544];
	memset(ucsi_rx, 0x5a, sizeof(ucsi_rx));
	ucsi_rx[0] = 0x0b; ucsi_rx[1] = 0x80; ucsi_rx[2] = 0; ucsi_rx[3] = 0;
	ucsi_rx[8] = 0x11; ucsi_rx[9] = 0; ucsi_rx[10] = 0; ucsi_rx[11] = 0;
	ucsi_rx[543] = 0xa5;
	rpos = desc[3];
	rx[rpos / 4] = cid | 9;
	rx[rpos / 4 + 1] = 1;
	rx[rpos / 4 + 2] = 200;
	rx[rpos / 4 + 3] = 344;
	memcpy(rx + rpos / 4 + 4, ucsi_rx, 200);
	rpos += 16 + 200;
	rx[rpos / 4] = cid | 12; /* CONT */
	rx[rpos / 4 + 1] = 1;
	rx[rpos / 4 + 2] = 344;
	rx[rpos / 4 + 3] = 0;
	memcpy(rx + rpos / 4 + 4, ucsi_rx + 200, 344);
	desc[3] = rpos + 16 + 344;
	assert(hes_soccp_poll(20002, &out) == HES_SOCCP_READY);
	assert(aux.rx_calls == 1 && aux.last_len == 544 && !memcmp(aux.last_pkt, ucsi_rx, 544));

	/* Close channel -> client receives down notification and poll reports LOST. */
	rpos = desc[3];
	rx[rpos / 4] = cid | 3; /* CLOSE */
	rx[rpos / 4 + 1] = 0;
	desc[3] = rpos + 8;
	assert(hes_soccp_poll(20003, &out) == HES_SOCCP_LOST);
	assert(!hes_soccp_is_up() && aux.down_calls == 1);
}
#endif

int main(void)
{
#ifdef HES_TEST_SOCCP
	test_soccp();
	test_soccp_mux();
#endif
	test_wire();
	test_power();
	if (hes_battery_ocv_estimate)
		test_ocv();
	else
		puts("OCV tests skipped (link HesBatteryOcv.c)");
	if (hes_sleep_keys_sample) {
		test_sleep_keys();
		test_sleep_policy();
	} else {
		puts("Sleep tests skipped (link HesSleepProto.c)");
	}
	if (hes_adsp_batt_decode)
		test_adsp_batt();
	else
		puts("ADSP battery tests skipped (link HesAdspBattProto.c)");
	test_tsens();
	test_curve();
	test_thermal_faults();
	test_tach();
	puts("HES-W00 power, TSENS and fan tests passed");
	return 0;
}
