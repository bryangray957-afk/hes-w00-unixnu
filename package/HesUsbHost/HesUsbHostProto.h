/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#ifndef HES_USB_HOST_PROTO_H
#define HES_USB_HOST_PROTO_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "../BaldurMacos27Services/HesAppsSmmuResources.h"
#include "HesUsbHostHw.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Pure calculations on snapshots. No volatile accesses or DMA publication. */
enum hes_dwc3_ip {
	HES_DWC3_USB3 = 0x5533, HES_DWC3_USB31 = 0x3331, HES_DWC3_USB32 = 0x3332
};

struct hes_dwc3_version {
	enum hes_dwc3_ip ip;
	uint32_t revision;
};

/* ver_number is ignored for USB3. Compare revisions only within one IP. */
bool hes_dwc3_version(uint32_t gsnpsid, uint32_t ver_number,
                      struct hes_dwc3_version *out);
bool hes_dwc3_host_gctl(uint32_t gctl, uint32_t hwparams0, uint32_t *out);
uint32_t hes_dwc3_guctl_sparse(uint32_t guctl, bool enable);
uint32_t hes_dwc3_guctl_refclkper(uint32_t guctl);
uint32_t hes_dwc3_gusb2phycfg(uint32_t value, bool suspend);
uint32_t hes_dwc3_gusb3pipectl(uint32_t value, bool suspend);
bool hes_dwc3_grxfsiz_depth(enum hes_dwc3_ip ip, uint32_t value, uint32_t *words);

struct hes_xhci_caps {
	uint32_t version, op, doorbells, runtime;
	uint32_t slots, ports, interrupters, scratchpads, context_bytes;
	bool ac64;
};

/* First eight capability DWORDs in CPU order. All offsets are bytes.
 * Port IDs are 1-based. Doorbell zero is the command ring. */
bool hes_xhci_caps_decode(const uint32_t *regs, size_t count, struct hes_xhci_caps *out);
bool hes_xhci_cap_offset(const struct hes_xhci_caps *caps, uint32_t dword, uint32_t *out);
bool hes_xhci_op_offset(const struct hes_xhci_caps *caps, uint32_t reg, uint32_t *out);
bool hes_xhci_port_offset(const struct hes_xhci_caps *caps, uint32_t port, uint32_t *out);
bool hes_xhci_doorbell_offset(const struct hes_xhci_caps *caps, uint32_t slot, uint32_t *out);
bool hes_xhci_interrupter_offset(const struct hes_xhci_caps *caps, uint32_t index, uint32_t *out);

struct hes_xhci_port {
	bool connected, enabled, overcurrent, resetting, powered;
	uint32_t link_state, speed_id, changes;
};
bool hes_xhci_port_decode(uint32_t portsc, struct hes_xhci_port *out);
/* Snapshot filter preserves ALL other bits, including command bits. For a
 * hardware acknowledgement use ack_write, which also neutralizes commands. */
uint32_t hes_xhci_port_filter(uint32_t portsc, uint32_t ack);
bool hes_xhci_port_ack_write(uint32_t portsc, uint32_t ack, uint32_t *out);

#define HES_TRB_BYTES 16u
enum hes_trb_type {
	HES_TRB_NORMAL = 1, HES_TRB_SETUP = 2, HES_TRB_DATA = 3, HES_TRB_STATUS = 4,
	HES_TRB_LINK = 6, HES_TRB_ENABLE_SLOT = 9, HES_TRB_DISABLE_SLOT = 10,
	HES_TRB_ADDRESS_DEVICE = 11, HES_TRB_CONFIGURE_ENDPOINT = 12,
	HES_TRB_EVALUATE_CONTEXT = 13, HES_TRB_NOOP_COMMAND = 23,
	HES_TRB_TRANSFER_EVENT = 32, HES_TRB_COMMAND_COMPLETION = 33,
	HES_TRB_PORT_CHANGE = 34
};

/* Zero unused fields. parameter is a DMA address, immediate little-endian
 * Setup packet, or opaque Transfer Event data when event_data is set.
 * length is 8 for Setup and the 24-bit event length for Transfer Events.
 * in applies to Data/Status only. The Setup TRT is derived from the packet. */
struct hes_trb {
	enum hes_trb_type type;
	uint64_t parameter;
	uint32_t length, slot, endpoint, port, completion;
	bool cycle, ioc, in, toggle, event_data, isp;
};

/* One 16-byte little-endian TRB. Decode rejects unsupported formats.
 * These buffers are ordinary RAM, never live controller-owned ring memory. */
bool hes_trb_encode(const struct hes_trb *trb, uint8_t *dst, size_t capacity);
bool hes_trb_decode(const uint8_t *src, size_t bytes, struct hes_trb *out);
/* Plan one unsplit control transfer. Returns 2 or 3 TRBs, zero on error.
 * buffer_bytes bounds the DMA buffer, capacity counts output TRBs.
 * Assign individual cycle bits with the ring cursor before encoding. */
size_t hes_control_td(const uint8_t *setup, size_t bytes, uint64_t buffer,
                      size_t buffer_bytes, struct hes_trb *out, size_t capacity);

enum hes_ring_kind { HES_RING_PRODUCER, HES_RING_EVENT };
struct hes_ring {
	enum hes_ring_kind kind;
	uint64_t base;
	uint32_t count, index;
	bool cycle;
};

/* Single segment. Producers reserve the last entry for a Link with TC.
 * The caller tracks free space and checks event ownership before advancing.
 * link is mandatory for producers, zeroed on non-wrap. No Link on events. */
bool hes_ring_init(struct hes_ring *ring, enum hes_ring_kind kind,
                   uint64_t base, uint32_t count);
bool hes_ring_advance(struct hes_ring *ring, struct hes_trb *link);

enum hes_usb_role { HES_ROLE_NONE, HES_ROLE_HOST, HES_ROLE_DEVICE };
enum hes_orientation { HES_CC_UNKNOWN, HES_CC1, HES_CC2 };
enum hes_vbus { HES_VBUS_UNKNOWN, HES_VBUS_SAFE0, HES_VBUS_LOCAL, HES_VBUS_EXTERNAL };

struct hes_ucsi_status {
	enum hes_usb_role role;
	bool connected, source;
	uint32_t power_mode, partner;
};

/* First DWORD of a validated GET_CONNECTOR_STATUS payload, not a GLINK frame. */
bool hes_ucsi_status_decode(const uint8_t *payload, size_t bytes, struct hes_ucsi_status *out);

enum hes_typec_phase {
	HES_TC_IDLE, HES_TC_REQUEST_SOURCE, HES_TC_HOST_SOURCE, HES_TC_HOST_SINK,
	HES_TC_DEVICE, HES_TC_QUIESCE
};

struct hes_typec_state {
	enum hes_typec_phase phase;
	enum hes_orientation orientation;
};

struct hes_typec_sample {
	struct hes_ucsi_status status;
	enum hes_orientation orientation; /* independent, confirmed for this attach */
	enum hes_vbus vbus;
	bool fresh, fault, source_authorized, stopped;
};

/* Start zeroed. One step per fresh observation or timeout. REQUEST_SOURCE
 * permits a single request to the power owner on entry. QUIESCE requires
 * stop, source withdrawal and acknowledgement before any new role. */
bool hes_typec_step(struct hes_typec_state *state, const struct hes_typec_sample *sample);

/* ---- Session C: SMMU identity planning, DWC3/xHCI host helpers, repeater & VBUS ---- */
struct hes_usb_smmu_plan {
	uint32_t slot;
	uint32_t bank;
	uint32_t pages;
	uint32_t oas;
	bool reuse_slot;
};

/* Plans a Stage-1 coherent identity context for SID 0x40 on qsmmu-v500.
 * Never picks a bank referenced by another stream or the top two DPU banks. */
bool hes_usb_smmu_plan(uint32_t cr0, uint32_t id0, uint32_t id1, uint32_t id2,
                       const uint32_t *smrs, const uint32_t *s2crs, size_t stream_count,
                       const uint32_t *cb_sctlrs, size_t bank_count,
                       struct hes_usb_smmu_plan *out);
bool hes_usb_smmu_plan_excluding(uint32_t cr0, uint32_t id0, uint32_t id1, uint32_t id2,
                       const uint32_t *smrs, const uint32_t *s2crs, size_t stream_count,
                       const uint32_t *cb_sctlrs, size_t bank_count,
                       const struct hes_apps_smmu_resources *, struct hes_usb_smmu_plan *out);

/* Populates 64 L1 entries (T0SZ=28, 1 GiB blocks): 0..1 unmapped, 2..63 WB-RWA ISH. */
bool hes_usb_smmu_build_l1_identity(uint64_t *l1_entries, size_t count);

/* Clears LWS when AppleUSBXHCI tries to force U3 on an active connected+enabled port. */
uint32_t hes_xhci_u3_suspend_guard(uint32_t portsc_old, uint32_t write_val);

/* Host GCTL1 quirks (L1 suspend threshold, disable HS/SS parkmode, EL_23 gap). */
uint32_t hes_dwc3_host_gctl1(uint32_t gctl1, const struct hes_dwc3_version *ver);

struct hes_usb_reg_pair {
	uint8_t reg;
	uint8_t val;
};

/* Returns the 13-step PMIH010X eUSB2 repeater host tuning sequence (live FDT). */
size_t hes_usb_repeater_host_seq(struct hes_usb_reg_pair *out, size_t cap);

/* Combines UCSI connector status with optional BATTMGR VBUS reading. */
enum hes_vbus hes_usb_derive_vbus(const struct hes_ucsi_status *ucsi,
                                  bool battmgr_valid, bool battmgr_usb_online,
                                  uint32_t battmgr_usb_mv);

#ifdef __cplusplus
}
#endif
#endif
