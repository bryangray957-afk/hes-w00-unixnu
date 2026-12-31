// SPDX-License-Identifier: BSD-2-Clause-Patent
#ifndef HES_USB_HOST_APPLE_H
#define HES_USB_HOST_APPLE_H

#include <stdint.h>
#include "HesUsbHostProto.h"

struct HesUsbHostTree {
	uint32_t ports;
	uint32_t hubs;
	uint32_t devices;
	uint32_t interfaces;
	uint32_t hid;
};

/* Attaches HesUsbHostNub ("usb-host0") and runtime-adopted AppleUSBXHCI.
 * core_va must remain mapped for the lifetime of the host controller. */
bool hes_usb_apple_start(const struct hes_xhci_caps *caps, volatile uint32_t *core_va,
                         uint32_t dwc3_id, uint32_t smmu_info);
void hes_usb_apple_stop(void);
bool hes_usb_apple_running(void);
void hes_usb_apple_poll_tree(struct HesUsbHostTree *out, uint32_t *cmd_out,
                             uint32_t *sts_out, uint32_t *p1_out, uint32_t *p2_out);
void hes_usb_apple_kick_poll(void);
void hes_usb_apple_set_typec_props(uint32_t ucsi_state, uint32_t ucsi_status,
                                   uint32_t tc_phase, uint32_t vbus, uint32_t orient);

#endif /* HES_USB_HOST_APPLE_H */
