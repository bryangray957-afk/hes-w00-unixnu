/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#include "HesAudioGeniI2c.h"
#include "HesAudioHapticsHw.h"
#include "HesAw8693xProto.h"
#include "HesFs192xProbe.h"

#define M_CMD_DONE           (1U << 0)
#define M_CMD_ERRORS         (0x3EU | (1U << 9) | (1U << 11) | (1U << 14))
#define M_NACK               (1U << 10)
#define M_BUS_PROTO          (1U << 12)
#define M_ARB_LOST           (1U << 13)
#define M_RX_FIFO_UNDERRUN   (1U << 24)
#define M_RX_FIFO_OVERRUN    (1U << 25)
#define M_TX_FIFO_UNDERRUN   (1U << 28)
#define M_TX_FIFO_OVERRUN    (1U << 29)
#define M_FIFO_EVENTS        ((3U << 26) | (1U << 30))
#define M_CMD_ACTIVE         (1U << 0)
#define M_ABORT              (1U << 1)
#define I2C_STOP_STRETCH     (1U << 2)
#define TX_WORD_COUNT        0x0FFFFFFFU
#define RX_WORD_COUNT        0x01FFFFFFU
#define POLL_LIMIT           8192U

bool hes_geni_is_i2c(uint32_t fw_revision)
{
	return ((fw_revision >> 8) & 0xFFU) == 3U;
}

bool hes_geni_i2c_cmd0(uint32_t op, uint32_t addr, uint32_t *out)
{
	if (!out || addr > 0x7FU || (op != HES_GENI_I2C_WRITE && op != HES_GENI_I2C_READ))
		return false;
	*out = (op << 27) | (addr << 9);
	return true;
}

enum hes_geni_result hes_geni_i2c_decode_irq(uint32_t irq, bool expired)
{
	/* Failure and DONE may be latched in the same sample. */
	if (irq & M_NACK)
		return HES_GENI_NACK;
	if (irq & M_ARB_LOST)
		return HES_GENI_ARB_LOST;
	if (irq & M_BUS_PROTO)
		return HES_GENI_BUS_PROTO;
	if (irq & M_TX_FIFO_OVERRUN)
		return HES_GENI_TX_FIFO_OVERRUN;
	if (irq & M_TX_FIFO_UNDERRUN)
		return HES_GENI_TX_FIFO_UNDERRUN;
	if (irq & M_RX_FIFO_OVERRUN)
		return HES_GENI_RX_FIFO_OVERRUN;
	if (irq & M_RX_FIFO_UNDERRUN)
		return HES_GENI_RX_FIFO_UNDERRUN;
	if (irq & M_CMD_ERRORS)
		return HES_GENI_CMD_ERROR;
	if (irq & M_CMD_DONE)
		return HES_GENI_DONE;
	return expired ? HES_GENI_TIMEOUT : HES_GENI_PENDING;
}

static bool write_allowed(const struct hes_geni_i2c *io, uint32_t addr, uint32_t reg)
{
	if (!io || !io->read32 || !io->write32 || !io->delay_us || reg > UINT8_MAX)
		return false;
	const uint32_t bus = io->bus;
	/* Protect every PA selector, including unknown registers. The probe's
	 * two-byte read allowlist can never authorize a transmit operation. */
	const bool read_only = hes_fs192x_allow_read(bus, addr, reg, 2U);
	if (bus == HES_FS_BUS && (addr == HES_FS_CH1_ADDR || addr == HES_FS_CH2_ADDR))
		return false;
	return !read_only && bus == HES_AW_BUS &&
	       (addr == HES_AW_RIGHT_ADDR || addr == HES_AW_LEFT_ADDR);
}

static bool ready(const struct hes_geni_i2c *io)
{
	/* Inherit four MSB-first bytes per FIFO word, low byte first. Wrong
	 * packing could turn even an ID selector into a different register. */
	void *ctx = io->ctx;
	return hes_geni_is_i2c(io->read32(ctx, GENI_FW_REVISION_RO)) &&
	       (io->read32(ctx, GENI_SER_M_CLK_CFG) & 1U) &&
	       !(io->read32(ctx, GENI_IF_DISABLE_RO) & 1U) &&
	       !(io->read32(ctx, GENI_DMA_MODE_EN) & 1U) &&
	       io->read32(ctx, GENI_TX_PACKING_CFG0) == 0x7F8FEU &&
	       io->read32(ctx, GENI_TX_PACKING_CFG1) == 0xFFEFEU &&
	       io->read32(ctx, GENI_RX_PACKING_CFG0) == 0x7F8FEU &&
	       io->read32(ctx, GENI_RX_PACKING_CFG1) == 0xFFEFEU &&
	       !(io->read32(ctx, GENI_STATUS) & (M_CMD_ACTIVE | (1U << 12))) &&
	       !(io->read32(ctx, GENI_TX_FIFO_STATUS) & TX_WORD_COUNT) &&
	       !(io->read32(ctx, GENI_RX_FIFO_STATUS) & RX_WORD_COUNT) &&
	       hes_geni_i2c_decode_irq(io->read32(ctx, GENI_M_IRQ_STATUS), false) == HES_GENI_PENDING;
}

/* Issue one FIFO command. For a register read the selector holds SCL for
 * the following repeated START. No bus clear, reset or clock programming. */
static enum hes_geni_result command(const struct hes_geni_i2c *io, uint32_t addr,
                                    uint32_t reg, const uint8_t *data, uint32_t len,
                                    uint8_t *rx)
{
	uint32_t cmd;
	if (!write_allowed(io, addr, reg) ||
	    !hes_geni_i2c_cmd0(rx ? HES_GENI_I2C_READ : HES_GENI_I2C_WRITE, addr, &cmd))
		return HES_GENI_REFUSED;
	if (!ready(io))
		return HES_GENI_NOT_READY;

	void *ctx = io->ctx;
	const uint32_t tx_len = rx ? 0U : len + 1U;
	if (!rx && !len)
		cmd |= I2C_STOP_STRETCH;
	io->write32(ctx, rx ? GENI_I2C_RX_TRANS_LEN : GENI_I2C_TX_TRANS_LEN, rx ? 1U : tx_len);
	io->write32(ctx, GENI_M_CMD0, cmd);

	uint32_t sent = 0, irq = 0;
	enum hes_geni_result rc = HES_GENI_TIMEOUT;
	for (unsigned tick = 0; tick < POLL_LIMIT; ++tick) {
		irq = io->read32(ctx, GENI_M_IRQ_STATUS);
		rc = hes_geni_i2c_decode_irq(irq, tick + 1U == POLL_LIMIT);
		if (rc == HES_GENI_DONE) {
			if (sent != tx_len)
				rc = HES_GENI_TX_FIFO_UNDERRUN;
			else if (rx) {
				uint32_t count = io->read32(ctx, GENI_RX_FIFO_STATUS) & RX_WORD_COUNT;
				if (count == 1U)
					*rx = (uint8_t)io->read32(ctx, GENI_RX_FIFOn);
				else
					rc = count ? HES_GENI_RX_FIFO_OVERRUN : HES_GENI_RX_FIFO_UNDERRUN;
			}
			break;
		}
		if (rc != HES_GENI_PENDING)
			break;
		/* One word whenever empty works for any TX FIFO depth. */
		if (sent < tx_len && !(io->read32(ctx, GENI_TX_FIFO_STATUS) & TX_WORD_COUNT)) {
			uint32_t word = 0;
			for (unsigned shift = 0; shift < 32 && sent < tx_len; shift += 8, ++sent)
				word |= (sent ? (uint32_t)data[sent - 1U] : reg) << shift;
			io->write32(ctx, GENI_TX_FIFOn, word);
		}
		io->delay_us(ctx, 1);
	}
	if (rc != HES_GENI_DONE && (io->read32(ctx, GENI_STATUS) & M_CMD_ACTIVE)) {
		io->write32(ctx, GENI_M_CMD_CTRL_REG, M_ABORT);
		for (unsigned i = 0; i < 100 && (io->read32(ctx, GENI_STATUS) & M_CMD_ACTIVE); ++i)
			io->delay_us(ctx, 1);
		irq |= io->read32(ctx, GENI_M_IRQ_STATUS);
	}
	/* W1C on this SE only. Leave unrelated lines alone. */
	irq &= M_CMD_DONE | M_CMD_ERRORS | M_NACK | M_BUS_PROTO | M_ARB_LOST |
	       M_RX_FIFO_UNDERRUN | M_RX_FIFO_OVERRUN | M_TX_FIFO_UNDERRUN |
	       M_TX_FIFO_OVERRUN | M_FIFO_EVENTS;
	if (irq)
		io->write32(ctx, GENI_M_IRQ_CLEAR, irq);
	return rc;
}

enum hes_geni_result hes_geni_i2c_read_reg8(const struct hes_geni_i2c *io,
                                          uint32_t addr, uint32_t reg, uint8_t *value)
{
	if (!value)
		return HES_GENI_REFUSED;
	enum hes_geni_result rc = command(io, addr, reg, NULL, 0, NULL);
	return rc == HES_GENI_DONE ? command(io, addr, reg, NULL, 0, value) : rc;
}

enum hes_geni_result hes_geni_i2c_write_reg8(const struct hes_geni_i2c *io,
                                           uint32_t addr, uint32_t reg, uint8_t value)
{
	if (!write_allowed(io, addr, reg))
		return HES_GENI_REFUSED;
	/* Only the assignments used by the one-shot RTP and stop plans. */
	if (!((reg == HES_AW_PLAYCFG2 && value <= HES_AW_GAIN_MAX) ||
	      (reg == HES_AW_PLAYCFG3 && (value == 1U || value == 3U || value == 9U || value == 11U)) ||
	      (reg == HES_AW_PLAYCFG4 && value == 1U)))
		return HES_GENI_REFUSED;
	return command(io, addr, reg, &value, 1, NULL);
}

enum hes_geni_result hes_geni_aw_chip_id(const struct hes_geni_i2c *io,
                                        uint32_t addr, uint16_t *id)
{
	uint8_t hi, lo;
	if (!id)
		return HES_GENI_REFUSED;
	enum hes_geni_result rc = hes_geni_i2c_read_reg8(io, addr, HES_AW_CHIPIDH, &hi);
	if (rc == HES_GENI_DONE)
		rc = hes_geni_i2c_read_reg8(io, addr, HES_AW_CHIPIDL, &lo);
	if (rc == HES_GENI_DONE)
		*id = (uint16_t)((uint16_t)hi << 8 | lo);
	return rc;
}

/* AW8693X v1.4. Use finite single-channel RTP so no inherited RAM slot,
 * loop count or host timer determines the amount of drive data. */
enum {
	AW_RTPCFG1 = 0x2D, AW_RTPCFG2 = 0x2E, AW_RTPDATA = 0x32,
	AW_SYSCTRL2 = 0x44, AW_SYSCTRL3 = 0x45, AW_SYSCTRL4 = 0x46,
	AW_SYSCTRL5 = 0x47, AW_PWMCFG1 = 0x48,
	AW_SAMPLES = 288, AW_DURATION_MS = 12, AW_GAIN = 0x10,
	AW_WATCHDOG_US = 24000
};

static bool status(const struct hes_geni_i2c *io, struct hes_aw_snapshot *s)
{
	return hes_geni_i2c_read_reg8(io, s->addr, HES_AW_SYSST, &s->sysst) == HES_GENI_DONE &&
	       hes_geni_i2c_read_reg8(io, s->addr, HES_AW_SYSINT, &s->sysint) == HES_GENI_DONE &&
	       hes_geni_i2c_read_reg8(io, s->addr, HES_AW_GLBRD5, &s->glbrd5) == HES_GENI_DONE &&
	       hes_geni_i2c_read_reg8(io, s->addr, HES_AW_PLAYCFG1, &s->playcfg1) == HES_GENI_DONE;
}

static bool drive_ready(const struct hes_geni_i2c *io, const struct hes_aw_snapshot *s)
{
	/* Bypass only. Codes 0..5 select 6 V, then steps are 250 mV. */
	const uint32_t vref = s->playcfg1;
	const uint32_t mv = 6000U + (vref > 5U ? vref - 5U : 0U) * 250U;
	if (vref > HES_AW_VREF_MAX || mv > HES_AW_BOOST_MAX_MV ||
	    (s->glbrd5 & 0x0FU) || hes_aw8693x_decode_status(s->sysst | s->sysint).faults)
		return false;

	/* Never guess the motor's resonance or reconfigure the inherited
	 * supply, sample clock, broadcast address or FIFO partition. */
	uint8_t hi, lo, pwm;
	struct hes_aw_calibration cal;
	if (hes_geni_i2c_read_reg8(io, s->addr, HES_AW_F0_H, &hi) != HES_GENI_DONE ||
	    hes_geni_i2c_read_reg8(io, s->addr, HES_AW_F0_L, &lo) != HES_GENI_DONE ||
	    !hes_aw8693x_calibrate(hes_aw8693x_f0_decihz((uint16_t)(hi << 8 | lo)), &cal) ||
	    hes_geni_i2c_read_reg8(io, s->addr, AW_PWMCFG1, &pwm) != HES_GENI_DONE ||
	    !(pwm & 0x80U) || !(pwm & 0x7FU))
		return false;

	static const struct { uint8_t reg, mask, expected; } checks[] = {
		{ HES_AW_PLAYCFG3, 0xF4, 0 }, /* no automatic boost or brake */
		{ AW_RTPCFG1, 0xFF, 8 },      /* raw mono, 2048-byte FIFO */
		{ AW_RTPCFG2, 0xFF, 0 },
		{ AW_SYSCTRL2, 0x40, 0 },     /* no external waveform clock */
		{ AW_SYSCTRL3, 0x64, 0 },     /* no forced state or RAM access */
		{ AW_SYSCTRL4, 0x63, 0 },     /* 24 kHz, internal clock, gain enabled */
		{ AW_SYSCTRL5, 0x80, 0 }      /* unicast only */
	};
	for (size_t i = 0; i < sizeof(checks) / sizeof(checks[0]); ++i) {
		uint8_t value;
		if (hes_geni_i2c_read_reg8(io, s->addr, checks[i].reg, &value) != HES_GENI_DONE ||
		    (value & checks[i].mask) != checks[i].expected)
			return false;
	}
	return true;
}

static bool apply(const struct hes_geni_i2c *io, uint32_t addr,
                  const struct hes_aw_write *writes, size_t count)
{
	for (size_t i = 0; i < count; ++i) {
		const struct hes_aw_write w = writes[i];
		if (!write_allowed(io, addr, w.reg))
			return false;
		uint8_t value = w.bits, old;
		if (w.mask != 0xFFU) {
			if (w.reg == HES_AW_PLAYCFG4 ||
			    hes_geni_i2c_read_reg8(io, addr, w.reg, &old) != HES_GENI_DONE)
				return false;
			value |= old & ~w.mask;
		}
		if (hes_geni_i2c_write_reg8(io, addr, w.reg, value) != HES_GENI_DONE)
			return false;
		/* Never read or retry a trigger. Every preceding write must stick. */
		if (w.reg != HES_AW_PLAYCFG4 &&
		    (hes_geni_i2c_read_reg8(io, addr, w.reg, &old) != HES_GENI_DONE || old != value))
			return false;
	}
	return true;
}

static bool verify_stop(const struct hes_geni_i2c *io, struct hes_aw_snapshot *s)
{
	/* Qualify the no-play handshake while still idle, before ARM. */
	const struct hes_aw_write no_play[] = {
		{ HES_AW_PLAYCFG3, 3, 3 }, { HES_AW_PLAYCFG4, 0xFF, 1 }
	};
	if (!apply(io, s->addr, no_play, 2))
		return false;
	io->delay_us(io->ctx, 1000);
	return status(io, s) && !(s->glbrd5 & 0x0FU) &&
	       !hes_aw8693x_decode_status(s->sysst | s->sysint).faults;
}

static enum hes_geni_result abort_buzz(const struct hes_geni_i2c *io,
                                      struct hes_aw_snapshot *s, enum hes_geni_result error)
{
	struct hes_aw_plan stop;
	if (!hes_aw8693x_plan(HES_AW_RTP, HES_AW_ABORT, s, NULL, &stop) ||
	    !apply(io, stop.addr, stop.writes, stop.count))
		return HES_GENI_VERIFY_FAILED;
	io->delay_us(io->ctx, 1000);
	return status(io, s) && !(s->glbrd5 & 0x0FU) ? error : HES_GENI_VERIFY_FAILED;
}

enum hes_geni_result hes_geni_aw_buzz(const struct hes_geni_i2c *io, uint32_t addr)
{
	if (!write_allowed(io, addr, AW_RTPDATA) || !io->now_us)
		return HES_GENI_REFUSED;
	uint16_t id;
	enum hes_geni_result rc = hes_geni_aw_chip_id(io, addr, &id);
	if (rc != HES_GENI_DONE)
		return rc;
	if (!hes_aw8693x_chip_id_valid(id))
		return HES_GENI_REFUSED;

	struct hes_aw_snapshot s = { .bus = io->bus, .addr = addr, .chip_id = id };
	if (!status(io, &s) || !drive_ready(io, &s))
		return HES_GENI_REFUSED;

	/* Two zero-mean triangle cycles, 144 signed samples each. */
	uint8_t samples[AW_SAMPLES];
	for (unsigned i = 0; i < AW_SAMPLES; ++i) {
		int phase = (int)(i % 144U);
		samples[i] = (uint8_t)(phase < 36 ? phase : phase < 108 ? 72 - phase : phase - 144);
	}
	const struct hes_aw_wave wave = {
		.mode = HES_AW_RTP, .gain = AW_GAIN, .duration_ms = AW_DURATION_MS,
		.samples = sizeof(samples), .plays = 1, .content_verified = true
	};
	if (wave.gain > HES_AW_GAIN_MAX || !hes_aw8693x_wave_valid(&wave))
		return HES_GENI_REFUSED;

	const uint64_t before = io->now_us(io->ctx);
	s.stop_verified = verify_stop(io, &s);
	s.drive_verified = s.stop_verified && io->now_us(io->ctx) > before && drive_ready(io, &s);
	struct hes_aw_plan plan;
	if (!hes_aw8693x_plan(HES_AW_STANDBY, HES_AW_ARM, &s, NULL, &plan) ||
	    !hes_aw8693x_plan(plan.next, HES_AW_PLAY, &s, &wave, &plan))
		return HES_GENI_REFUSED;

	const uint64_t start = io->now_us(io->ctx);
	if (!apply(io, plan.addr, plan.writes, plan.count))
		return abort_buzz(io, &s, HES_GENI_VERIFY_FAILED);
	io->delay_us(io->ctx, 1000);
	if (!status(io, &s) || (s.glbrd5 & 0x0FU) != 8U ||
	    ((s.sysst | s.sysint) & 0x09U) ||
	    !hes_aw8693x_plan(HES_AW_RTP, HES_AW_OBSERVE, &s, NULL, &plan) ||
	    plan.next != HES_AW_RTP || io->now_us(io->ctx) - start >= AW_WATCHDOG_US)
		return abort_buzz(io, &s, HES_GENI_VERIFY_FAILED);

	/* One transaction, never refill or retry. Empty FIFO returns to standby
	 * independently of worker scheduling or loss of I2C after the burst. */
	rc = command(io, addr, AW_RTPDATA, samples, sizeof(samples), NULL);
	if (rc != HES_GENI_DONE)
		return abort_buzz(io, &s, rc);
	for (unsigned i = 0; i < 48; ++i) {
		io->delay_us(io->ctx, 500);
		if (io->now_us(io->ctx) - start >= AW_WATCHDOG_US)
			break;
		if (!status(io, &s) ||
		    !hes_aw8693x_plan(HES_AW_RTP, HES_AW_OBSERVE, &s, NULL, &plan))
			return abort_buzz(io, &s, HES_GENI_VERIFY_FAILED);
		if (plan.next == HES_AW_STANDBY)
			return HES_GENI_DONE;
		if (plan.next != HES_AW_RTP)
			return abort_buzz(io, &s, HES_GENI_VERIFY_FAILED);
	}
	return abort_buzz(io, &s, HES_GENI_TIMEOUT);
}
