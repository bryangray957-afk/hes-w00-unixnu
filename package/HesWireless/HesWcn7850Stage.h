/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#ifndef HES_WCN7850_STAGE_H
#define HES_WCN7850_STAGE_H

#include <sys/kpi_mbuf.h>

#include "HesWcn7850BtFw.h"
#include "HesWcn7850Fw.h"
#include "HesWcn7850Pcie.h"
#include "HesWcn7850Transport.h"

/* Optional platform handoff, mode 3 only. All memory, callback code and
 * reservations are provider-owned and must remain valid after the worker
 * exits. Keep streams quiesced on failure until the provider shuts them down.
 * No firmware address is accepted from the boot command line. */
struct hes_wcn_wifi_stage {
	struct hes_wcn_fw_layout images;
	struct hes_wcn_stage1 translation;
	struct hes_wcn_ring rings[HES_RING_COUNT];
	struct hes_wcn_runtime runtime;
	struct hes_wcn_dma_layout dma_layout;
	struct hes_wcn_transport transport;
	struct hes_wcn_qmi_config client;
	struct hes_wcn_ipcr ipcr;
	/* Exclusively reserve the context and streams. boot() publishes DMA,
	 * drives the observed READY/M0 and channel completions via Fw, and
	 * returns the length of the WLFW NEW_SERVER datagram in ipcr.rx. */
	bool (*claim)(void *ctx);
	size_t (*boot)(void *ctx, const struct hes_wcn_fw_plan *, struct hes_wcn_runtime *);
	void (*finish)(void *ctx, bool attached);
	int (*output)(mbuf_t);
	int (*request)(unsigned long, void *);
	int (*kernel_request)(unsigned long, void *, void *, uint32_t);
};

struct hes_wcn_bt_stage {
	const uint8_t *file;
	size_t size;
	hes_wcn_bt_set_rate set_rate;
	const uint8_t *nvm;
	size_t nvm_size;
	struct hes_wcn_bt_uart_lifecycle lifecycle;
};

#ifdef __cplusplus
extern "C" {
#endif
#ifdef HES_WCN_STAGE_IMPL
struct hes_wcn_wifi_stage *hes_wcn_staged_kiwi_v2(void);
const struct hes_wcn_bt_stage *hes_wcn_staged_hmtbtfw20(void);
#else
struct hes_wcn_wifi_stage *hes_wcn_staged_kiwi_v2(void) __attribute__((weak_import));
const struct hes_wcn_bt_stage *hes_wcn_staged_hmtbtfw20(void) __attribute__((weak_import));
#endif
#ifdef __cplusplus
}
#endif
#endif
