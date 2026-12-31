/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#ifndef HES_AUDIO_GENI_I2C_H
#define HES_AUDIO_GENI_I2C_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Byte offsets relative to a QUPv3 serial engine. */
enum hes_geni_reg {
	GENI_STATUS           = 0x040,
	GENI_SER_M_CLK_CFG    = 0x048,
	GENI_IF_DISABLE_RO    = 0x064,
	GENI_FW_REVISION_RO   = 0x068,
	GENI_DMA_MODE_EN      = 0x258,
	GENI_TX_PACKING_CFG0  = 0x260,
	GENI_TX_PACKING_CFG1  = 0x264,
	GENI_I2C_TX_TRANS_LEN = 0x26C,
	GENI_I2C_RX_TRANS_LEN = 0x270,
	GENI_RX_PACKING_CFG0  = 0x284,
	GENI_RX_PACKING_CFG1  = 0x288,
	GENI_M_CMD0           = 0x600,
	GENI_M_CMD_CTRL_REG   = 0x604,
	GENI_M_IRQ_STATUS     = 0x610,
	GENI_M_IRQ_CLEAR      = 0x618,
	GENI_TX_FIFOn         = 0x700,
	GENI_RX_FIFOn         = 0x780,
	GENI_TX_FIFO_STATUS   = 0x800,
	GENI_RX_FIFO_STATUS   = 0x804
};

enum hes_geni_i2c_op {
	HES_GENI_I2C_WRITE = 1,
	HES_GENI_I2C_READ = 2
};

enum hes_geni_result {
	HES_GENI_DONE,
	HES_GENI_PENDING,
	HES_GENI_NACK,
	HES_GENI_ARB_LOST,
	HES_GENI_BUS_PROTO,
	HES_GENI_TX_FIFO_OVERRUN,
	HES_GENI_TX_FIFO_UNDERRUN,
	HES_GENI_RX_FIFO_OVERRUN,
	HES_GENI_RX_FIFO_UNDERRUN,
	HES_GENI_CMD_ERROR,
	HES_GENI_TIMEOUT,
	HES_GENI_REFUSED,
	HES_GENI_NOT_READY,
	HES_GENI_VERIFY_FAILED
};

/* One exclusively owned, already configured SE. Delays are in microseconds.
 * The monotonic clock is required for the haptic watchdog. */
struct hes_geni_i2c {
	uint32_t bus;
	void *ctx;
	uint32_t (*read32)(void *ctx, uint32_t offset);
	void (*write32)(void *ctx, uint32_t offset, uint32_t value);
	void (*delay_us)(void *ctx, uint32_t us);
	uint64_t (*now_us)(void *ctx);
};

bool hes_geni_is_i2c(uint32_t fw_revision);
bool hes_geni_i2c_cmd0(uint32_t op, uint32_t addr, uint32_t *out);
enum hes_geni_result hes_geni_i2c_decode_irq(uint32_t irq, bool expired);

/* Register selectors are transmitted too. Only the two AW unicast targets
 * may use this transport, even for a one-byte read. */
enum hes_geni_result hes_geni_i2c_read_reg8(const struct hes_geni_i2c *io,
                                          uint32_t addr, uint32_t reg, uint8_t *value);
enum hes_geni_result hes_geni_i2c_write_reg8(const struct hes_geni_i2c *io,
                                           uint32_t addr, uint32_t reg, uint8_t value);
enum hes_geni_result hes_geni_aw_chip_id(const struct hes_geni_i2c *io,
                                        uint32_t addr, uint16_t *id);
enum hes_geni_result hes_geni_aw_buzz(const struct hes_geni_i2c *io, uint32_t addr);
enum hes_geni_result hes_geni_aw_play(const struct hes_geni_i2c *io, uint32_t channel_mask,
                                      uint32_t waveform_id, uint32_t gain, uint32_t duration_ms);

#ifdef __cplusplus
}
#endif
#endif
