/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#ifndef HES_APPS_RSC_PROTO_H
#define HES_APPS_RSC_PROTO_H
#include <stdbool.h>
#include <stdint.h>
#include "HesQcomRpmh.h"
#ifdef __cplusplus
extern "C" {
#endif

enum hes_apps_rsc_result {
    HES_APPS_RSC_OK = 0, HES_APPS_RSC_ARGUMENT, HES_APPS_RSC_BUSY,
    HES_APPS_RSC_IO, HES_APPS_RSC_TIMEOUT, HES_APPS_RSC_LOST,
    HES_APPS_RSC_RESPONSE
};

struct hes_apps_rsc_io {
    void *ctx;
    bool (*read)(void *, uint32_t, uint32_t *);
    bool (*write)(void *, uint32_t, uint32_t);
    void (*delay)(void *); /* bounded 10 us pause */
};

/* One owner for DRV2/TCS0. The caller serializes all transactions, keeps this
 * object for the kernel lifetime, and never discards an uncertain request.
 * No IRQ handler accesses this state; completion is polled by its writer. */
struct hes_apps_rsc_owner {
    uint32_t drv_id, count, addresses[HES_RPMH_MAX_COMMANDS];
    uint32_t values[HES_RPMH_MAX_COMMANDS], msgids[HES_RPMH_MAX_COMMANDS];
    bool pending, added_irq;
};

enum hes_apps_rsc_result hes_apps_rsc_transaction(
    struct hes_apps_rsc_owner *, const struct hes_apps_rsc_io *,
    const uint32_t *addresses, const uint32_t *values, unsigned count);

/* Shared thread-context platform entry; owns the mapping and sleepable lock.
 * Addresses are cmd-db resource addresses, never host MMIO pointers. */
enum hes_apps_rsc_result hes_apps_rsc_vote(
    const uint32_t *addresses, const uint32_t *values, unsigned count);
#ifdef __cplusplus
}
#endif
#endif
