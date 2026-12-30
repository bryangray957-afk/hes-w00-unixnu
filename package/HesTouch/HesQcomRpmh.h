/* SPDX-License-Identifier: BSD-2-Clause-Patent */
/*
 * RPMh helpers for the HES-W00 touch rails: find a resource in the AOP command
 * database (cmd-db) and describe the register writes of one active-only request
 * in a TCS of the application processor's RSC, for both register layouts (the
 * RSC's major version 3 moved the TCS registers).
 *
 * Ported from UniXNU-baldur package/BaldurPlatformIpc/BaldurQcomRpmh.h
 * (BSD-2-Clause-Patent) under hes_ names. Nothing here touches hardware: the
 * owner applies the writes and waits for completion.
 */
#ifndef HES_QCOM_RPMH_H
#define HES_QCOM_RPMH_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define HES_CMD_DB_MAGIC        0x0c0330dbU
#define HES_RPMH_MAX_LEVELS     16U
#define HES_RPMH_MAX_COMMANDS   4U
#define HES_RPMH_MAX_WRITES     (3U * HES_RPMH_MAX_COMMANDS + 6U)

/* VRM resources: register offsets from the cmd-db address. */
#define HES_RPMH_VRM_VOLTAGE    0x0U /* millivolts */
#define HES_RPMH_VRM_ENABLE     0x4U
#define HES_RPMH_VRM_MODE       0x8U
#define HES_RPMH_VRM_MODE_HPM   7U
#define HES_RPMH_SLAVE(address) (((address) >> 16) & 7U)
#define HES_RPMH_SLAVE_VRM      4U

/* A finished command has issued (bit 8) and completed (bit 16). */
#define HES_RPMH_CMD_DONE       0x00010100U

struct hes_rpmh_resource {
	uint32_t address;
	uint16_t levels[HES_RPMH_MAX_LEVELS];
	unsigned level_count;
};

enum hes_rpmh_status {
	HES_RPMH_OK       = 0,
	HES_RPMH_NO_DB    = -1,
	HES_RPMH_MISSING  = -2,
	HES_RPMH_CORRUPT  = -3,
	HES_RPMH_NO_LEVEL = -4,
	HES_RPMH_ARGUMENT = -5,
};

/* Looks name (up to 8 characters) up in a copy of the command database; levels
 * are the ARC's voltage levels (aux data) when it has them. */
int hes_rpmh_cmd_db_find(const uint8_t *db, size_t bytes, const char *name,
                         struct hes_rpmh_resource *out);
/* The ARC level index for a request of at least level (the highest index when
 * level is above all of them; 0 turns the vote off). */
int hes_rpmh_level_index(const struct hes_rpmh_resource *r, uint32_t level, uint32_t *index);

struct hes_rpmh_write {
	uint32_t offset;
	uint32_t value;
};

/* Register layout of an RSC DRV; offsets are relative to the TCS block. */
struct hes_rsc_layout {
	uint32_t tcs_stride, cmd_stride;
	uint32_t irq_status, irq_clear, wait_for_cmpl, control, status, cmd_enable;
	uint32_t cmd_msgid, cmd_addr, cmd_data, cmd_status;
};

/* The layout for a DRV whose id register reads drv_id (major version in bits 23:16). */
struct hes_rsc_layout hes_rpmh_rsc_layout(uint32_t drv_id);
/* The writes of an active request of count (<= 4) data commands in TCS tcs, in
 * order, ending with the trigger. Returns the number of writes, 0 on bad
 * arguments. */
unsigned hes_rpmh_active_request(const struct hes_rsc_layout *l, unsigned tcs,
                                 const uint32_t *addresses, const uint32_t *values, unsigned count,
                                 struct hes_rpmh_write *writes, unsigned capacity);
/* The writes that return the TCS to idle after its request completed. */
unsigned hes_rpmh_finish(const struct hes_rsc_layout *l, unsigned tcs,
                         struct hes_rpmh_write *writes, unsigned capacity);

#ifdef __cplusplus
}
#endif

#endif /* HES_QCOM_RPMH_H */
