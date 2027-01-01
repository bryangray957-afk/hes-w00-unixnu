/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#ifndef HES_POWER_PROTO_H
#define HES_POWER_PROTO_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "HesPowerHw.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Candidate BATTMGR scalar GET dialect, not an Honor OEM command set. */
#define HES_BATTMGR_OWNER         32778U
#define HES_BATTMGR_REQ_RESP      1U
#define HES_BATTMGR_BATTERY_GET   0x30U
#define HES_BATTMGR_USB_GET       0x32U
#define HES_BATTMGR_HEADER_BYTES  12U
#define HES_BATTMGR_PACKET_BYTES  24U

/* HES-W00 .117 honor_oem_glink, GET only. This is not the normalized
 * 24-byte HesAdspBattProto record. The DSP returns a 512-byte data area. */
#define HES_HONOR_GAUGE_OWNER      0x800eU
#define HES_HONOR_GAUGE_GET        0x10000U
#define HES_HONOR_GAUGE_PROPERTY   7U
#define HES_HONOR_GAUGE_DATA_BYTES 48U
#define HES_HONOR_GAUGE_REQ_BYTES  20U
#define HES_HONOR_GAUGE_RESP_BYTES 532U

struct hes_honor_gauge {
	uint32_t capacity_hundredths;
	uint32_t full_mah;
	uint32_t remaining_mah;
};

enum hes_honor_gauge_result {
	HES_HONOR_GAUGE_IGNORE,
	HES_HONOR_GAUGE_REJECTED,
	HES_HONOR_GAUGE_VALID
};

enum hes_power_field {
	HES_BAT_STATUS,
	HES_BAT_PRESENT,
	HES_BAT_CAPACITY,
	HES_BAT_VOLTAGE,
	HES_BAT_CURRENT,
	HES_BAT_TEMP,
	HES_USB_ONLINE,
	HES_USB_VOLTAGE,
	HES_USB_CURRENT,
	HES_POWER_FIELDS
};

enum hes_battery_status {
	HES_BAT_CHARGING = 1,
	HES_BAT_DISCHARGING = 2,
	HES_BAT_NOT_CHARGING = 3,
	HES_BAT_FULL = 4
};

enum hes_current_polarity {
	HES_CURRENT_UNVERIFIED = 0,
	HES_POSITIVE_CHARGES,
	HES_NEGATIVE_CHARGES
};

struct hes_battery_format {
	uint32_t units_per_percent; /* 1 or 100 */
	uint32_t units_per_c;       /* 10 or 100 */
	uint32_t units_per_ma;      /* 1 (mA, live HES-W00) or 1000 (uA) */
	enum hes_current_polarity polarity;
};

/* Zero at the start of every sweep and on timeout, link loss or role change.
 * Keep only one GET in flight. The wire has no transaction number. */
struct hes_power_poll {
	uint32_t valid;
	int32_t raw[HES_POWER_FIELDS];
	bool gauge_valid;
	struct hes_honor_gauge gauge; /* only this sweep, never carried forward */
};

bool hes_power_gauge_request(uint8_t *dst, size_t size);
/* Out is unchanged unless VALID. Matching errors complete just this GET;
 * unrelated owners/properties cannot complete an outstanding request. */
enum hes_honor_gauge_result hes_power_gauge_response(
    const uint8_t *src, size_t size, struct hes_honor_gauge *out);
bool hes_power_gauge_valid(const struct hes_honor_gauge *sample);

struct hes_battery {
	enum hes_battery_status status;
	uint32_t percent;
	uint32_t voltage_mv;
	int32_t net_ma; /* positive into the battery, negative out */
	int32_t temp_deci_c;
};

struct hes_usb_input {
	bool online;
	uint32_t voltage_mv;
	uint32_t input_ma;
};

/* Header functions accept a prefix of a larger buffer. The packet decoders
 * require exactly one scalar packet. All buffers may be unaligned. */
bool hes_power_encode_header(uint8_t *dst, size_t size, uint32_t opcode);
bool hes_power_decode_header(const uint8_t *src, size_t size, uint32_t *opcode);
bool hes_power_encode_request(uint8_t *dst, size_t size, enum hes_power_field field);
bool hes_power_decode_request(const uint8_t *src, size_t size, enum hes_power_field *field);

/* Response construction is for offline replay fixtures only. */
bool hes_power_encode_response(uint8_t *dst, size_t size, enum hes_power_field field,
                               int32_t raw, uint32_t result);
/* A rejected reply invalidates the expected field even if previously seen. */
bool hes_power_decode_response(const uint8_t *src, size_t size, enum hes_power_field expected,
                               struct hes_power_poll *poll);

/* Returns true when capacity and temperature match the live-observed Honor
 * uninitialized SOCCP placeholder pair (cap=5000, temp=2700). */
bool hes_power_is_placeholder_gauge(const struct hes_power_poll *poll);

/* Independent validity domains. Only consume an output on true. */
bool hes_power_read_battery(const struct hes_power_poll *poll,
                            const struct hes_battery_format *format, struct hes_battery *out);
bool hes_power_read_usb(const struct hes_power_poll *poll, struct hes_usb_input *out);

/* Address arithmetic only. Code is a bare 12-bit value. Status additionally
 * checks VALID and fault flags. Conversion failures set *mc to INT32_MIN. */
bool hes_tsens_status_address(uint32_t bank, uint32_t sensor, uint32_t *address);
bool hes_tsens_code_to_mc(uint32_t code, int32_t *mc);
bool hes_tsens_status_to_mc(uint32_t status, int32_t *mc);
/* One complete sweep in bank and sensor order. Never skip a failed sensor. */
bool hes_tsens_hottest_mc(const uint32_t *statuses, size_t count, int32_t *mc);

#ifdef __cplusplus
}
#endif
#endif
