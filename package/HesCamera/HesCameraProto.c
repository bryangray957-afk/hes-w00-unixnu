/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#include "HesCameraProto.h"

#define POLL_US                 10U
#define POLL_LIMIT              2000U /* 20 ms */

/* ---- Clock, power domain and pad state ---- */

bool hes_cam_gate_offset_valid(uint32_t offset, uint32_t window)
{
	return offset != 0U && (offset & 3U) == 0U && window >= 4U && offset <= window - 4U;
}

/* All-ones is what a dead bus returns. It must never count as "on". */
bool hes_cam_branch_running(uint32_t cbcr)
{
	return (cbcr & 0x80000001U) == 1U;
}

bool hes_cam_voted_branch_running(uint32_t cbcr)
{
	return (cbcr & 0x80000000U) == 0U;
}

bool hes_cam_gdsc_on(uint32_t gdscr)
{
	return gdscr != UINT32_MAX && (gdscr & 0x80000000U) != 0U;
}

/* TLMM: function in bits 5:2, output enable in bit 9; input bit 0, output bit 1. */
bool hes_cam_reset_released(uint32_t ctl, uint32_t io)
{
	return (ctl & 0x3CU) == 0U && (ctl & 0x200U) != 0U && (io & 3U) == 3U;
}

bool hes_cam_bus_pin_idle(uint32_t ctl, uint32_t io)
{
	return ctl != UINT32_MAX && (ctl & 0x3CU) != 0U && (io & 1U) != 0U;
}

/* ---- Sensor identification ---- */

const uint16_t hes_cam_id_regs[HES_CAM_ID_REG_COUNT] = { 0x300BU, 0x0000U, 0x0016U, 0x03F0U };

/* Reference IDs of public sensor drivers. None is confirmed on this board. */
static const struct hes_cam_id_match known_ids[] = {
	{ 0x300BU, 0x0D42U, "OV13B10 (reference)" },
	{ 0x300BU, 0x2740U, "OV2740 (reference)" },
	{ 0x300BU, 0x5675U, "OV5675 (reference)" },
	{ 0x300BU, 0x885AU, "OV8856 (reference)" },
	{ 0x0000U, 0x38EEU, "S5KJNS (reference)" },
	{ 0x0016U, 0x0355U, "IMX355 (reference)" },
	{ 0x0016U, 0x0577U, "IMX577 (reference)" },
	{ 0x03F0U, 0x08A8U, "GC08A8 (reference)" }
};

bool hes_cam_id_request_valid(const struct hes_cam_id_request *req)
{
	if (!req || req->addr != HES_CAM_SENSOR_ADDR || req->len == 0U ||
	    req->len > HES_CAM_ID_MAX_BYTES)
		return false;
	for (size_t i = 0; i < HES_CAM_ID_REG_COUNT; ++i) {
		if (req->reg == hes_cam_id_regs[i])
			return true;
	}
	return false;
}

bool hes_cam_decode_id(const uint8_t *data, size_t len, uint16_t *id)
{
	if (!data || !id || len == 0U || len > HES_CAM_ID_MAX_BYTES)
		return false;
	const uint32_t ones = len == 1U ? 0xFFU : 0xFFFFU;
	const uint32_t value = len == 1U ? (uint32_t)data[0] : ((uint32_t)data[0] << 8) | data[1];
	if (value == 0U || value == ones)
		return false;
	*id = (uint16_t)value;
	return true;
}

const struct hes_cam_id_match *hes_cam_find_id(uint16_t reg, uint16_t id)
{
	for (size_t i = 0; i < sizeof(known_ids) / sizeof(known_ids[0]); ++i) {
		if (known_ids[i].reg == reg && known_ids[i].id == id)
			return &known_ids[i];
	}
	return NULL;
}

const char *hes_cam_result_name(enum hes_cam_result result)
{
	switch (result) {
	case HES_CAM_OK:        return "ok";
	case HES_CAM_REFUSED:   return "refused";
	case HES_CAM_NOT_READY: return "controller not ready";
	case HES_CAM_NACK:      return "nack";
	case HES_CAM_BUS_ERROR: return "bus error";
	case HES_CAM_TIMEOUT:   return "timeout";
	case HES_CAM_BAD_ID:    return "blank id";
	}
	return "?";
}

static bool io_ok(const struct hes_cam_io *io)
{
	return io && io->read32 && io->write32 && io->delay_us;
}

/* ---- CCI, queue 0 of one master ---- */

#define CCI_QUEUE_START         0x008U
#define CCI_READ_DATA(m)        (0x118U + 0x100U * (m))
#define CCI_READ_LEVEL(m)       (0x11CU + 0x100U * (m))
#define CCI_EXEC_WORDS(m)       (0x300U + 0x200U * (m))
#define CCI_CUR_WORDS(m)        (0x304U + 0x200U * (m))
#define CCI_LOAD(m)             (0x310U + 0x200U * (m))
#define CCI_IRQ_GLOBAL_CLEAR    0xC00U
#define CCI_IRQ_CLEAR           0xC08U

#define CCI_CMD_SET_PARAM       1U
#define CCI_CMD_REPORT          8U
#define CCI_CMD_WRITE           9U
#define CCI_CMD_READ            10U
#define CCI_REPORT_IRQ          (1U << 8)

struct cci_bits {
	uint32_t read_done, report, error, nack;
};

static const struct cci_bits cci_bits[2] = {
	{ 1U << 0,  1U << 4,  0x18000EE6U, 0x18000000U },
	{ 1U << 12, 1U << 16, 0x60EE6000U, 0x60000000U }
};

static void cci_clear(const struct hes_cam_io *io, uint32_t bits)
{
	io->write32(io->ctx, CCI_IRQ_CLEAR, bits);
	io->write32(io->ctx, CCI_IRQ_GLOBAL_CLEAR, 1U);
}

static enum hes_cam_result cci_run(const struct hes_cam_io *io, uint32_t m,
                                   uint32_t command, uint32_t done)
{
	const struct cci_bits *b = &cci_bits[m];
	const uint32_t ours = b->read_done | b->report | b->error;

	cci_clear(io, ours);
	io->write32(io->ctx, CCI_LOAD(m), CCI_CMD_SET_PARAM | (HES_CAM_SENSOR_ADDR << 4));
	io->write32(io->ctx, CCI_LOAD(m), command);
	io->write32(io->ctx, CCI_LOAD(m), CCI_CMD_REPORT | CCI_REPORT_IRQ);
	io->write32(io->ctx, CCI_EXEC_WORDS(m), io->read32(io->ctx, CCI_CUR_WORDS(m)));
	io->write32(io->ctx, CCI_QUEUE_START, 1U << (2U * m));

	for (unsigned i = 0; i < POLL_LIMIT; ++i) {
		const uint32_t status = io->read32(io->ctx, HES_CCI_IRQ_STATUS);
		if ((status & b->error) != 0U) {
			cci_clear(io, ours);
			return (status & b->nack) != 0U ? HES_CAM_NACK : HES_CAM_BUS_ERROR;
		}
		if ((status & done) == done) {
			cci_clear(io, ours);
			return HES_CAM_OK;
		}
		io->delay_us(io->ctx, POLL_US);
	}
	return HES_CAM_TIMEOUT;
}

enum hes_cam_result hes_cci_read_id(const struct hes_cam_io *io, uint32_t master,
                                    const struct hes_cam_id_request *req, uint16_t *id)
{
	if (!io_ok(io) || !id || master > 1U || !hes_cam_id_request_valid(req))
		return HES_CAM_REFUSED;
	const struct cci_bits *b = &cci_bits[master];
	const uint32_t need = b->read_done | b->report | b->error;
	const uint32_t version = io->read32(io->ctx, HES_CCI_HW_VERSION);
	const uint32_t timing = io->read32(io->ctx, HES_CCI_SCL_CTL(master));
	if (version == 0U || version == UINT32_MAX || timing == 0U || timing == UINT32_MAX ||
	    (io->read32(io->ctx, HES_CCI_IRQ_MASK) & need) != need ||
	    io->read32(io->ctx, CCI_CUR_WORDS(master)) != 0U ||
	    io->read32(io->ctx, CCI_READ_LEVEL(master)) != 0U)
		return HES_CAM_NOT_READY;

	/* The register address is the only payload that ever goes out. */
	enum hes_cam_result rc = cci_run(io, master, CCI_CMD_WRITE | (2U << 4) |
	    ((uint32_t)(req->reg >> 8) << 8) | ((uint32_t)(req->reg & 0xFFU) << 16), b->report);
	if (rc != HES_CAM_OK)
		return rc;
	rc = cci_run(io, master, CCI_CMD_READ | ((uint32_t)req->len << 4), b->read_done | b->report);
	if (rc != HES_CAM_OK)
		return rc;
	if (io->read32(io->ctx, CCI_READ_LEVEL(master)) != 1U)
		return HES_CAM_BUS_ERROR;

	/* The first byte of the FIFO word is the controller's own header. */
	const uint32_t word = io->read32(io->ctx, CCI_READ_DATA(master));
	const uint8_t data[2] = { (uint8_t)(word >> 8), (uint8_t)(word >> 16) };
	return hes_cam_decode_id(data, req->len, id) ? HES_CAM_OK : HES_CAM_BAD_ID;
}

/* ---- QUPv3 GENI I2C, FIFO mode ---- */

#define SE_DMA_MODE_EN          0x258U
#define SE_TX_PACKING0          0x260U
#define SE_TX_PACKING1          0x264U
#define SE_TX_LEN               0x26CU
#define SE_RX_LEN               0x270U
#define SE_RX_PACKING0          0x284U
#define SE_RX_PACKING1          0x288U
#define SE_M_CMD0               0x600U
#define SE_M_CMD_CTRL           0x604U
#define SE_M_IRQ_CLEAR          0x618U
#define SE_TX_FIFO              0x700U
#define SE_RX_FIFO              0x780U
#define SE_TX_FIFO_STATUS       0x800U
#define SE_RX_FIFO_STATUS       0x804U

/* Four bytes per FIFO word, first byte on the wire in bits 7:0. */
#define SE_PACKING0             0x7F8FEU
#define SE_PACKING1             0xFFEFEU

#define SE_PROTOCOL_I2C         3U
#define SE_OP_WRITE             (1U << 27)
#define SE_OP_READ              (2U << 27)
#define SE_ADDR_SHIFT           9U
#define SE_STOP_STRETCH         (1U << 2)
#define SE_CANCEL               (1U << 2)
#define SE_ABORT                (1U << 1)

#define SE_IRQ_DONE             (1U << 0)
#define SE_IRQ_CANCELLED        (1U << 4)
#define SE_IRQ_ABORTED          (1U << 5)
#define SE_IRQ_NACK             (1U << 10)
/* Command faults, bus protocol, arbitration and FIFO errors. */
#define SE_IRQ_ERRORS           (0xEU | (1U << 12) | (1U << 13) | (3U << 24) | (3U << 28))

static bool se_wait(const struct hes_cam_io *io, uint32_t bits, uint32_t *status)
{
	for (unsigned i = 0; i < POLL_LIMIT; ++i) {
		*status = io->read32(io->ctx, HES_GENI_M_IRQ_STATUS);
		if ((*status & bits) != 0U)
			return true;
		io->delay_us(io->ctx, POLL_US);
	}
	return false;
}

static void se_stop(const struct hes_cam_io *io)
{
	uint32_t status;
	io->write32(io->ctx, SE_M_CMD_CTRL, SE_CANCEL);
	if (!se_wait(io, SE_IRQ_CANCELLED, &status)) {
		io->write32(io->ctx, SE_M_CMD_CTRL, SE_ABORT);
		(void)se_wait(io, SE_IRQ_ABORTED, &status);
	}
	io->write32(io->ctx, SE_M_IRQ_CLEAR, io->read32(io->ctx, HES_GENI_M_IRQ_STATUS));
}

static enum hes_cam_result se_finish(const struct hes_cam_io *io)
{
	uint32_t status;
	if (!se_wait(io, SE_IRQ_DONE | SE_IRQ_NACK | SE_IRQ_ERRORS, &status)) {
		se_stop(io);
		return HES_CAM_TIMEOUT;
	}
	if ((status & (SE_IRQ_NACK | SE_IRQ_ERRORS)) != 0U) {
		if ((io->read32(io->ctx, HES_GENI_STATUS) & 1U) != 0U)
			se_stop(io);
		else
			io->write32(io->ctx, SE_M_IRQ_CLEAR, status);
		return (status & SE_IRQ_NACK) != 0U ? HES_CAM_NACK : HES_CAM_BUS_ERROR;
	}
	io->write32(io->ctx, SE_M_IRQ_CLEAR, status);
	return HES_CAM_OK;
}

enum hes_cam_result hes_se_read_id(const struct hes_cam_io *io,
                                   const struct hes_cam_id_request *req, uint16_t *id)
{
	if (!io_ok(io) || !id || !hes_cam_id_request_valid(req))
		return HES_CAM_REFUSED;
	const uint32_t firmware = io->read32(io->ctx, HES_GENI_FW_REVISION);
	if (firmware == UINT32_MAX || ((firmware >> 8) & 0xFFU) != SE_PROTOCOL_I2C ||
	    (io->read32(io->ctx, HES_GENI_STATUS) & 1U) != 0U ||
	    (io->read32(io->ctx, HES_GENI_SER_M_CLK_CFG) & 1U) == 0U ||
	    io->read32(io->ctx, SE_DMA_MODE_EN) != 0U ||
	    io->read32(io->ctx, SE_TX_PACKING0) != SE_PACKING0 ||
	    io->read32(io->ctx, SE_TX_PACKING1) != SE_PACKING1 ||
	    io->read32(io->ctx, SE_RX_PACKING0) != SE_PACKING0 ||
	    io->read32(io->ctx, SE_RX_PACKING1) != SE_PACKING1 ||
	    (io->read32(io->ctx, SE_TX_FIFO_STATUS) & 0x0FFFFFFFU) != 0U ||
	    (io->read32(io->ctx, SE_RX_FIFO_STATUS) & 0x01FFFFFFU) != 0U)
		return HES_CAM_NOT_READY;

	const uint32_t target = (uint32_t)req->addr << SE_ADDR_SHIFT;
	io->write32(io->ctx, SE_M_IRQ_CLEAR, io->read32(io->ctx, HES_GENI_M_IRQ_STATUS));
	io->write32(io->ctx, SE_TX_LEN, 2U);
	io->write32(io->ctx, SE_M_CMD0, SE_OP_WRITE | target | SE_STOP_STRETCH);
	io->write32(io->ctx, SE_TX_FIFO, (uint32_t)(req->reg >> 8) | ((uint32_t)(req->reg & 0xFFU) << 8));
	enum hes_cam_result rc = se_finish(io);
	if (rc != HES_CAM_OK)
		return rc;

	io->write32(io->ctx, SE_RX_LEN, req->len);
	io->write32(io->ctx, SE_M_CMD0, SE_OP_READ | target);
	rc = se_finish(io);
	if (rc != HES_CAM_OK)
		return rc;
	if ((io->read32(io->ctx, SE_RX_FIFO_STATUS) & 0x01FFFFFFU) != 1U)
		return HES_CAM_BUS_ERROR;
	const uint32_t word = io->read32(io->ctx, SE_RX_FIFO);
	const uint8_t data[2] = { (uint8_t)word, (uint8_t)(word >> 8) };
	return hes_cam_decode_id(data, req->len, id) ? HES_CAM_OK : HES_CAM_BAD_ID;
}

/* ---- PMH0101 flash LED ---- */

#define FLASH_ENABLE            0x80U
#define FLASH_TIMER_ENABLE      0x80U
#define FLASH_TIMER_STEP_MS     10U
#define FLASH_OFF_TRIES         3U

const char *hes_flash_result_name(enum hes_flash_result result)
{
	switch (result) {
	case HES_FLASH_OK:           return "ok";
	case HES_FLASH_REFUSED:      return "refused";
	case HES_FLASH_READ_ERROR:   return "read error";
	case HES_FLASH_UNSUPPORTED:  return "unsupported peripheral";
	case HES_FLASH_WRITE_ERROR:  return "write error, turned off";
	case HES_FLASH_VERIFY_ERROR: return "verify error, not enabled";
	case HES_FLASH_OFF_FAILED:   return "TURN-OFF NOT CONFIRMED";
	}
	return "?";
}

static uint32_t channel_count(uint32_t mask)
{
	uint32_t n = 0;
	for (uint32_t ch = 0; ch < HES_FLASH_CHANNELS; ++ch)
		n += (mask >> ch) & 1U;
	return n;
}

bool hes_flash_validate_request(const struct hes_flash_request *req)
{
	if (!req || req->mode != HES_FLASH_MODE_TORCH)
		return false;
	if (req->channels == 0U || (req->channels & ~HES_FLASH_CHANNEL_MASK) != 0U)
		return false;
	if (req->current_ma == 0U || req->current_ma > HES_FLASH_TORCH_MAX_MA)
		return false;
	if (req->duration_ms == 0U || req->duration_ms > HES_FLASH_TORCH_MAX_MS)
		return false;
	/* One step per channel is the least the hardware can do. */
	return req->current_ma >= channel_count(req->channels) * HES_FLASH_STEP_MA;
}

bool hes_flash_decode_census(const uint8_t *raw, size_t len, struct hes_flash_census *out)
{
	if (!raw || !out || len != 6U)
		return false;
	out->type = raw[0];
	out->subtype = raw[1];
	out->revision = raw[2];
	memcpy(out->status, raw + 3, sizeof(out->status));
	out->supported = raw[0] == HES_FLASH_TYPE_FLASH && raw[1] == HES_FLASH_SUBTYPE_4CH;
	return true;
}

bool hes_flash_read_census(const struct hes_spmi_ops *ops, uint32_t ppid,
                           struct hes_flash_census *out)
{
	static const uint8_t regs[6] = {
		HES_FLASH_PERPH_TYPE, HES_FLASH_PERPH_SUBTYPE, HES_FLASH_REVISION,
		HES_FLASH_STATUS1, HES_FLASH_STATUS2, HES_FLASH_STATUS3
	};
	uint8_t raw[6] = { 0 };
	if (!ops || !ops->read8 || !out)
		return false;
	for (size_t i = 0; i < sizeof(regs); ++i) {
		if (ops->read8(ops->ctx, ppid, regs[i], &raw[i]) != 0)
			return false;
	}
	return hes_flash_decode_census(raw, sizeof(raw), out);
}

size_t hes_flash_off_sequence(struct hes_flash_write *out, size_t cap)
{
	if (!out || cap < HES_FLASH_OFF_WRITES)
		return 0;
	size_t n = 0;
	out[n++] = (struct hes_flash_write){ HES_FLASH_CHANNEL_EN, 0U };
	out[n++] = (struct hes_flash_write){ HES_FLASH_MODULE_EN, 0U };
	for (uint32_t ch = 0; ch < HES_FLASH_CHANNELS; ++ch)
		out[n++] = (struct hes_flash_write){ (uint8_t)HES_FLASH_ITARGET(ch), 0U };
	return n;
}

size_t hes_flash_on_sequence(const struct hes_flash_request *req,
                             struct hes_flash_write *out, size_t cap)
{
	if (!out || cap < HES_FLASH_ON_WRITES || !hes_flash_validate_request(req))
		return 0;
	/* Rounds down, so the total never exceeds the request. */
	const uint32_t steps = req->current_ma / channel_count(req->channels) / HES_FLASH_STEP_MA;
	/* Hardware off timer as a second line of defence behind the turn-off. */
	const uint32_t ticks = (req->duration_ms + FLASH_TIMER_STEP_MS - 1U) / FLASH_TIMER_STEP_MS;
	size_t n = 0;
	/* 5 mA per step on every channel. */
	out[n++] = (struct hes_flash_write){ HES_FLASH_IRESOLUTION, 0U };
	for (uint32_t ch = 0; ch < HES_FLASH_CHANNELS; ++ch) {
		if (((req->channels >> ch) & 1U) == 0U)
			continue;
		out[n++] = (struct hes_flash_write){ (uint8_t)HES_FLASH_ITARGET(ch), (uint8_t)(steps - 1U) };
		out[n++] = (struct hes_flash_write){ (uint8_t)HES_FLASH_TIMER(ch),
		                                     (uint8_t)(FLASH_TIMER_ENABLE | (ticks - 1U)) };
		out[n++] = (struct hes_flash_write){ (uint8_t)HES_FLASH_STROBE(ch), 0U }; /* software */
	}
	out[n++] = (struct hes_flash_write){ HES_FLASH_MODULE_EN, FLASH_ENABLE };
	out[n++] = (struct hes_flash_write){ HES_FLASH_CHANNEL_EN, (uint8_t)req->channels };
	return n;
}

bool hes_flash_turn_off(const struct hes_spmi_ops *ops, uint32_t ppid)
{
	struct hes_flash_write off[HES_FLASH_OFF_WRITES];
	if (!ops || !ops->read8 || !ops->write8)
		return false;
	const size_t n = hes_flash_off_sequence(off, HES_FLASH_OFF_WRITES);
	for (unsigned attempt = 0; attempt < FLASH_OFF_TRIES; ++attempt) {
		uint8_t channels = 0xFFU, module = 0xFFU;
		for (size_t i = 0; i < n; ++i)
			(void)ops->write8(ops->ctx, ppid, off[i].reg, off[i].value);
		/* Judge by the hardware state, not by the write status. */
		if (ops->read8(ops->ctx, ppid, HES_FLASH_CHANNEL_EN, &channels) == 0 &&
		    ops->read8(ops->ctx, ppid, HES_FLASH_MODULE_EN, &module) == 0 &&
		    (channels & HES_FLASH_CHANNEL_MASK) == 0U && (module & FLASH_ENABLE) == 0U)
			return true;
	}
	return false;
}

enum hes_flash_result hes_flash_torch_pulse(const struct hes_spmi_ops *ops, uint32_t ppid,
                                            const struct hes_flash_request *req)
{
	struct hes_flash_write on[HES_FLASH_ON_WRITES];
	struct hes_flash_census census;
	if (!ops || !ops->read8 || !ops->write8 || !ops->delay_ms)
		return HES_FLASH_REFUSED;
	const size_t n = hes_flash_on_sequence(req, on, HES_FLASH_ON_WRITES);
	if (n == 0U)
		return HES_FLASH_REFUSED;
	if (!hes_flash_read_census(ops, ppid, &census))
		return HES_FLASH_READ_ERROR;
	if (!census.supported)
		return HES_FLASH_UNSUPPORTED;
	if (!hes_flash_turn_off(ops, ppid))
		return HES_FLASH_OFF_FAILED;

	/* Everything but the two enables, then read it all back. */
	enum hes_flash_result rc = HES_FLASH_OK;
	const size_t setup = n - 2U;
	for (size_t i = 0; i < setup && rc == HES_FLASH_OK; ++i) {
		if (ops->write8(ops->ctx, ppid, on[i].reg, on[i].value) != 0)
			rc = HES_FLASH_WRITE_ERROR;
	}
	for (size_t i = 0; i < setup && rc == HES_FLASH_OK; ++i) {
		uint8_t got = 0;
		if (ops->read8(ops->ctx, ppid, on[i].reg, &got) != 0 || got != on[i].value)
			rc = HES_FLASH_VERIFY_ERROR;
	}
	for (size_t i = setup; i < n && rc == HES_FLASH_OK; ++i) {
		if (ops->write8(ops->ctx, ppid, on[i].reg, on[i].value) != 0)
			rc = HES_FLASH_WRITE_ERROR;
	}
	if (rc == HES_FLASH_OK)
		ops->delay_ms(ops->ctx, req->duration_ms);
	/* A failed write may still have landed. */
	return hes_flash_turn_off(ops, ppid) ? rc : HES_FLASH_OFF_FAILED;
}
