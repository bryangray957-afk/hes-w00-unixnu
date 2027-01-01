/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#ifndef HES_WCN7850_STAGE_PROTO_H
#define HES_WCN7850_STAGE_PROTO_H

#include "HesWcn7850BtFw.h"
#include "HesWcn7850Fw.h"
#include "HesWcn7850Pcie.h"
#include "HesWcn7850Tables.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Validate an owner's proposed reservation. A free-looking SMR or disabled
 * context alone never establishes ownership. Bit 0 of word 1 is bank 64. */
struct hes_wcn_reservation {
	uint32_t ncb, rc_sid, ep_sid;
	struct hes_wcn_stage1 context;
	uint64_t reserved[2], shared[2], used_asids[4];
};
bool hes_wcn_stage_plan(const struct hes_wcn_reservation *r, struct hes_wcn_stage1 *out);

enum hes_wcn_blob_kind {
	HES_WCN_AMSS, HES_WCN_M3, HES_WCN_BDF, HES_WCN_BT_PATCH, HES_WCN_BT_NVM
};
#define HES_WCN_M3_MAX    (4U << 20)
#define HES_WCN_BDF_MAX   (8U << 20)
#define HES_WCN_BT_MAX    (4U << 20)
#define HES_WCN_DMA_PAGE  4096U

/* Cached sources can be unaligned. Only AMSS, M3 and the BHIe vectors
 * require DMA storage. BDF travels in QMI messages, BT over the UART. */
bool hes_wcn_stage_blob(enum hes_wcn_blob_kind kind, const uint8_t *data, size_t size);
bool hes_wcn_stage_prepare(const struct hes_wcn_fw_layout *images,
                           const uint8_t *bdf, size_t size, struct hes_wcn_fw_plan *out);

#define HES_WCN_SIOCGA80211 0xc02869c9UL
#define HES_WCN_SIOCSA80211 0x802869c8UL
#define HES_WCN_REQ_BYTES   40U
#define HES_WCN_DATA_MAX    0x3c00U
enum hes_wcn_selector {
	HES_WCN_IOC_SSID = 1, HES_WCN_IOC_BSSID = 9, HES_WCN_IOC_SCAN = 10,
	HES_WCN_IOC_STATE = 13, HES_WCN_IOC_POWER = 19, HES_WCN_IOC_ASSOCIATE = 20,
	HES_WCN_IOC_ASSOC_RESULT = 21, HES_WCN_IOC_ASSOC_STATUS = 50,
	/* Local en0 address extension. BSSID is the remote AP, never our MAC. */
	HES_WCN_IOC_MAC = 0x48455301
};

struct hes_wcn_ioctl_reply {
	uint32_t value, length;
	uint8_t data[40]; /* largest supported record is version + length + SSID */
};
/* Format only. Never follow the address in a caller's 64-bit request.
 * Capacity is the separate data buffer's limit. Zero length selects the
 * inline scalar ABI. On error leave the entire reply untouched. */
int hes_wcn_apple80211(unsigned long command, const void *request, size_t request_size,
                       size_t capacity, const uint8_t mac[6], struct hes_wcn_ioctl_reply *out);

/* QUP >= 2.5, 16 samples per bit, 12-bit integer divider and SER_CLK_EN. */
bool hes_wcn_uart_divider(uint64_t root_hz, uint32_t baud, uint32_t *cfg);

#ifdef KERNEL
/* Optional, kernel-lifetime handoff from the exclusive platform owner.
 * No MMIO addresses, firmware pointers or clock rates from boot arguments.
 * Wi-Fi and BT can be provisioned independently. Supply all six Wi-Fi
 * callbacks or none; BT-only binding requires a verified fixed root supporting
 * both setup baud rates and both lifecycle hooks. A complete Wi-Fi owner may
 * omit BT resources; unsupported BT roots cannot publish a BT stage. */
struct hes_wcn_wifi_stage;
struct hes_wcn_stage_grant {
	struct hes_wcn_reservation reservation;
	uint32_t node, port, instance, file_id;
};

struct hes_wcn_stage_owner {
	void *ctx;
	uint64_t se5_root_hz; /* verified fixed root throughout download, or zero */
	/* On success both streams are quiesced, clocks held, the BDF verified
	 * for this board. The supplied immutable map covers only the pinned
	 * arena and the already owned, one-page ITS doorbell at their stated IOVAs.
	 * Stage's arena is CPU-mapped Normal NC. All arena leaves must use
	 * AttrIndx 0 (Normal NC, MAIR0 Attr0=0x44) and SH=2 (Outer Shareable), matching
	 * the patched XNU WCOMB map, without cached aliases. Never clean shared
	 * context cache lines. Stage also pins immutable Normal NC 4K tables;
	 * the owner must use the supplied map's ttbr0 with NC/Outer Shareable
	 * table walks. It reserves only the exclusive bank/ASID, not new tables.
	 * On refusal no mapping or reservation may be retained. */
	bool (*reserve)(void *, const struct hes_wcn_image *arena,
	                const struct hes_wcn_smmu_map *,
	                const struct hes_wcn_wifi_stage *, struct hes_wcn_stage_grant *);
	/* Publish the BHI/BHIe plans and MHI contexts, then supply observed
	 * MHISTATUS. All waits must be bounded. Stage drains NC DMA stores before
	 * launch/doorbell and fences after a successful producer snapshot. The
	 * provider supplies ordered, bounded MMIO; producer reads the selected
	 * ER0/ER1 context through the same NC mapping, without cache maintenance.
	 * Empty is successful and returns the host RP. The complete arena includes all contexts,
	 * rings and IPCR buffers described by stage.dma_layout. */
	bool (*launch)(void *, const struct hes_wcn_fw_plan *);
	bool (*transition)(void *, enum hes_wcn_mhi_state, uint32_t *status);
	bool (*doorbell)(void *, enum hes_wcn_ring_id, uint64_t);
	bool (*producer)(void *, enum hes_wcn_ring_id, uint64_t *next);
	/* Synchronously quiesce both streams. True only after full teardown,
	 * including context disable and removal of all DMA references. */
	bool (*shutdown)(void *);
	/* Zero allows BT-only provisioning. Wi-Fi requires an already reserved
	 * physical GITS_TRANSLATER target, backed by real ITS/LPI resources and
	 * held through shutdown (or forever if teardown fails). No default or
	 * boot-argument target. The value is copied at bind and never replaced.
	 * reserve must validate map.msi_phys/msi_iova before allowing DMA; this
	 * field alone does not prove resource ownership or configure PCI MSI. */
	uint64_t msi_target;
	/* Optional BT UART lifecycle hooks, required for staged BT setup.
	 * They bracket Stage's single local SE5 rate change: stop must disable
	 * issue, require both FIFOs empty and clear both GENI active bits without
	 * changing clocks; restart must restore the inherited UART at the new
	 * rate and confirm the ready active state. A ready inherited SE5 UART
	 * has S_ACTIVE RX set, so Stage's setUartRate guard cannot succeed
	 * without stop; unknown RX bytes must not be discarded. Failure after
	 * stop leaves recovery to the owner. HesWcn7850BtUart provides bounded
	 * hooks for an already owned, configured FIFO UART; it cannot supply the
	 * platform's clock or interrupt ownership. */
	bool (*bt_uart_stop)(void *);
	bool (*bt_uart_restart)(void *);
};
bool hes_wcn_stage_bind(const struct hes_wcn_stage_owner *owner);
#endif

#ifdef __cplusplus
}
#endif
#endif
