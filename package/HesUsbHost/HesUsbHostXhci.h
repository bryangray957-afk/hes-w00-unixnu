/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#ifndef HES_USB_HOST_XHCI_H
#define HES_USB_HOST_XHCI_H

#include "HesUsbHostProto.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Byte offsets from the capability base. Reads of all ones fail closed.
 * Leave write32 NULL for census. delay is optional, once per failed poll. */
struct hes_xhci_io {
	void *context;
	uint32_t (*read32)(void *context, uint32_t offset);
	void (*write32)(void *context, uint32_t offset, uint32_t value);
	void (*delay)(void *context);
};

struct hes_xhci {
	struct hes_xhci_io io;
	uint32_t raw[8];
	struct hes_xhci_caps caps;
};

bool hes_usb_host_mode_allowed(uint32_t host_mode, uint32_t cdc_mode);
bool hes_xhci_probe(struct hes_xhci *hc, const struct hes_xhci_io *io);
bool hes_xhci_status(const struct hes_xhci *hc, uint32_t *cmd, uint32_t *sts);
bool hes_xhci_halt(const struct hes_xhci *hc, uint32_t polls);
bool hes_xhci_reset(const struct hes_xhci *hc, uint32_t polls);
bool hes_xhci_read_port(const struct hes_xhci *hc, uint32_t port, uint32_t *raw,
                        struct hes_xhci_port *snapshot);
bool hes_xhci_ack_port(const struct hes_xhci *hc, uint32_t port, uint32_t changes);

/* One software owner. Supply aligned, coherent or uncached little-endian
 * DWORD storage. Initialize only while stopped. Sizes are in bytes. */
struct hes_xhci_ring {
	struct hes_ring cursor;
	volatile uint32_t *words;
	size_t bytes;
	uint32_t pending;
};

bool hes_xhci_ring_init(struct hes_xhci_ring *r, enum hes_ring_kind kind, uint64_t dma,
                        volatile uint32_t *words, size_t bytes, uint32_t count);
bool hes_xhci_enqueue(struct hes_xhci_ring *r, const struct hes_trb *command);
bool hes_xhci_complete(struct hes_xhci_ring *r, const struct hes_trb *completion);
bool hes_xhci_dequeue(struct hes_xhci_ring *r, struct hes_trb *event);

struct hes_xhci_rings {
	struct hes_xhci_ring command, event;
};

/* One contiguous VM16K allocation, with 4 KiB xHC pages. Keep it pinned
 * from setup until a successful reset. The probe uses interrupter 0 polled. */
size_t hes_xhci_dma_bytes(const struct hes_xhci_caps *caps);
bool hes_xhci_setup(const struct hes_xhci *hc, struct hes_xhci_rings *rings,
                    uint64_t dma, volatile uint32_t *words, size_t bytes);
bool hes_xhci_run(const struct hes_xhci *hc, uint32_t polls);
bool hes_xhci_noop(const struct hes_xhci *hc, struct hes_xhci_rings *rings, uint32_t polls);

#ifdef __cplusplus
}
#endif
#endif
