/* SPDX-License-Identifier: BSD-2-Clause-Patent */
/*
 * Camera chip-ID reads and PMH0101 flash protocol. No hardware access of its
 * own: every register goes through a callback.
 *
 * The CCI, GENI and flash register layouts are the generic Qualcomm ones. They
 * have not been correlated with this board yet, so each entry point checks
 * the hardware state it depends on and refuses when it does not match.
 */
#ifndef HES_CAMERA_PROTO_H
#define HES_CAMERA_PROTO_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ---- Clock, power domain and pad state ---- */

/* Offset zero means "not supplied". */
bool hes_cam_gate_offset_valid(uint32_t offset, uint32_t window);
/* A directly enabled branch: requested and running. */
bool hes_cam_branch_running(uint32_t cbcr);
/* A voted branch: the enable lives elsewhere, only the halt bit counts. */
bool hes_cam_voted_branch_running(uint32_t cbcr);
bool hes_cam_gdsc_on(uint32_t gdscr);

/* Reset is a GPIO output, driven high, and the pad follows. */
bool hes_cam_reset_released(uint32_t ctl, uint32_t io);
/* Pin handed to a bus function and idling high, so its pull-up has power. */
bool hes_cam_bus_pin_idle(uint32_t ctl, uint32_t io);

/* ---- Sensor identification ---- */

#define HES_CAM_SENSOR_ADDR           0x36U /* the only target allowed */
#define HES_CAM_ID_MAX_BYTES          2U

struct hes_cam_id_request {
	uint8_t  addr; /* 7-bit */
	uint8_t  len;  /* 1 or 2 bytes, big-endian */
	uint16_t reg;
};

struct hes_cam_id_match {
	uint16_t    reg;
	uint16_t    id;
	const char *name; /* reference match, not proof of the fitted part */
};

#define HES_CAM_ID_REG_COUNT          4U
extern const uint16_t hes_cam_id_regs[HES_CAM_ID_REG_COUNT];

/* Refuses other targets (EEPROM, actuator) and registers outside the list. */
bool hes_cam_id_request_valid(const struct hes_cam_id_request *req);
/* False for bad arguments and for all-zero or all-one data. */
bool hes_cam_decode_id(const uint8_t *data, size_t len, uint16_t *id);
/* NULL: unknown, report the raw value. */
const struct hes_cam_id_match *hes_cam_find_id(uint16_t reg, uint16_t id);

enum hes_cam_result {
	HES_CAM_OK,
	HES_CAM_REFUSED,   /* bad request, nothing touched */
	HES_CAM_NOT_READY, /* controller not set up or busy, nothing written */
	HES_CAM_NACK,
	HES_CAM_BUS_ERROR,
	HES_CAM_TIMEOUT,
	HES_CAM_BAD_ID
};
const char *hes_cam_result_name(enum hes_cam_result result);

/* One controller. Offsets are bytes from its base. */
struct hes_cam_io {
	void *ctx;
	uint32_t (*read32)(void *ctx, uint32_t offset);
	void (*write32)(void *ctx, uint32_t offset, uint32_t value);
	void (*delay_us)(void *ctx, uint32_t us);
};

/* Registers for the read-only census. */
#define HES_CCI_HW_VERSION            0x000U
#define HES_CCI_IRQ_MASK              0xC04U
#define HES_CCI_IRQ_STATUS            0xC0CU
#define HES_CCI_SCL_CTL(m)            (0x100U + 0x100U * (m))
#define HES_GENI_STATUS               0x040U
#define HES_GENI_SER_M_CLK_CFG        0x048U
#define HES_GENI_FW_REVISION          0x068U
#define HES_GENI_M_IRQ_STATUS         0x610U

/* Both only use a controller that firmware left configured and idle. They set
 * no timing, reset, clock or pad register. Do not call again after a timeout. */
enum hes_cam_result hes_cci_read_id(const struct hes_cam_io *io, uint32_t master,
                                    const struct hes_cam_id_request *req, uint16_t *id);
enum hes_cam_result hes_se_read_id(const struct hes_cam_io *io,
                                   const struct hes_cam_id_request *req, uint16_t *id);

/* ---- Mode 3. Plans are data only. No stream-on or queue submission. ---- */

#define HES_CCI_PLAN_WORDS 16U /* software budget, including SET_PARAM and REPORT */

struct hes_cam_reg8 {
	uint32_t reg, value; /* check before narrowing to 16 and 8 bits */
};

/* Rear CCI0 master 1 queue 0. Returns zero without changing words on error. */
size_t hes_cci_plan_reg8(uint32_t master, uint32_t addr, const struct hes_cam_reg8 *seq,
                         size_t count, uint32_t *words, size_t capacity);

struct hes_cam_mode {
	uint32_t lanes, bits_per_pixel;
	uint64_t pixel_hz, link_hz; /* link_hz is the DDR clock, not the bit rate */
};

struct hes_cam_dphy {
	uint32_t phy, lane_bps;
	uint32_t lane_mask; /* logical clock bit 0, data lanes 1..4 */
	uint32_t hs_settle_ns, clk_settle_ns;
};

bool hes_cam_dphy_timing(uint32_t phy, const struct hes_cam_mode *mode, struct hes_cam_dphy *out);

enum hes_cam_route { HES_CAM_REAR, HES_CAM_FRONT };
enum hes_cam_stage {
	HES_CAM_BLOCKED, HES_CAM_PROBING, HES_CAM_IDENTIFIED, HES_CAM_PLANNED, HES_CAM_FAILED
};

struct hes_cam_prep {
	enum hes_cam_route route;
	enum hes_cam_stage stage;
	const struct hes_cam_id_match *sensor;
	struct hes_cam_dphy timing;
	uint32_t cci[HES_CCI_PLAN_WORDS];
	size_t cci_words;
	uint8_t se8[3]; /* front only, raw wire order */
};

/* One per probe. Both the controller and the matching PHY must be clocked. */
bool hes_cam_prep_begin(struct hes_cam_prep *p, enum hes_cam_route route, bool clocks_ok);
enum hes_cam_stage hes_cam_prep_id(struct hes_cam_prep *p, enum hes_cam_result rc,
                                    uint16_t reg, uint16_t id);
bool hes_cam_prep_plan(struct hes_cam_prep *p, bool clocks_ok, const struct hes_cam_mode *mode);

/* ---- PMH0101 flash LED ---- */

#define HES_FLASH_REVISION            0x01U
#define HES_FLASH_PERPH_TYPE          0x04U
#define HES_FLASH_PERPH_SUBTYPE       0x05U
#define HES_FLASH_STATUS1             0x06U
#define HES_FLASH_STATUS2             0x07U
#define HES_FLASH_STATUS3             0x09U
#define HES_FLASH_TIMER(ch)           (0x3EU + (ch))
#define HES_FLASH_ITARGET(ch)         (0x42U + (ch))
#define HES_FLASH_MODULE_EN           0x46U
#define HES_FLASH_IRESOLUTION         0x49U
#define HES_FLASH_STROBE(ch)          (0x4AU + (ch))
#define HES_FLASH_CHANNEL_EN          0x4EU

#define HES_FLASH_TYPE_FLASH          0x18U
#define HES_FLASH_SUBTYPE_4CH         0x07U
#define HES_FLASH_CHANNELS            4U
#define HES_FLASH_CHANNEL_MASK        0x0FU
#define HES_FLASH_STEP_MA             5U

/* Driver policy, far below the DT limits. Totals over all channels. */
#define HES_FLASH_TORCH_MAX_MA        100U
#define HES_FLASH_TORCH_MAX_MS        200U

enum hes_flash_mode {
	HES_FLASH_MODE_OFF = 0,
	HES_FLASH_MODE_TORCH = 1,
	HES_FLASH_MODE_FLASH = 2 /* always refused */
};

struct hes_flash_request {
	uint32_t mode;
	uint32_t channels; /* bit 0 is channel 1 */
	uint32_t current_ma;
	uint32_t duration_ms;
};

struct hes_flash_write {
	uint8_t reg;
	uint8_t value;
};

struct hes_flash_census {
	uint8_t type;
	uint8_t subtype;
	uint8_t revision;
	uint8_t status[3];
	bool    supported; /* type and subtype match the register map above */
};

struct hes_spmi_ops {
	void *ctx;
	/* Zero on success. */
	int (*read8)(void *ctx, uint32_t ppid, uint8_t reg, uint8_t *value);
	int (*write8)(void *ctx, uint32_t ppid, uint8_t reg, uint8_t value);
	void (*delay_ms)(void *ctx, uint32_t ms);
};

enum hes_flash_result {
	HES_FLASH_OK,
	HES_FLASH_REFUSED,       /* policy, nothing touched */
	HES_FLASH_READ_ERROR,
	HES_FLASH_UNSUPPORTED,   /* other peripheral, nothing written */
	HES_FLASH_WRITE_ERROR,   /* LED is off */
	HES_FLASH_VERIFY_ERROR,  /* LED was not enabled */
	HES_FLASH_OFF_FAILED     /* could not confirm that the LED is off */
};
const char *hes_flash_result_name(enum hes_flash_result result);

#define HES_FLASH_OFF_WRITES          6U
#define HES_FLASH_ON_WRITES           15U

bool hes_flash_validate_request(const struct hes_flash_request *req);
/* raw: TYPE, SUBTYPE, REVISION, STATUS1..3 */
bool hes_flash_decode_census(const uint8_t *raw, size_t len, struct hes_flash_census *out);
/* Reads only. write8 may be NULL. */
bool hes_flash_read_census(const struct hes_spmi_ops *ops, uint32_t ppid,
                           struct hes_flash_census *out);

/* Return the number of writes, zero when refused or cap is too small. The
 * enabling write is always the last one of hes_flash_on_sequence. */
size_t hes_flash_off_sequence(struct hes_flash_write *out, size_t cap);
size_t hes_flash_on_sequence(const struct hes_flash_request *req,
                             struct hes_flash_write *out, size_t cap);

/* Attempts every write even after errors, then reads the enables back. */
bool hes_flash_turn_off(const struct hes_spmi_ops *ops, uint32_t ppid);
/* One pulse. Always turns the LED off once anything may have been written. */
enum hes_flash_result hes_flash_torch_pulse(const struct hes_spmi_ops *ops, uint32_t ppid,
                                            const struct hes_flash_request *req);

#ifdef __cplusplus
}
#endif
#endif
