/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#ifndef HES_WCN7850_PROTO_H
#define HES_WCN7850_PROTO_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Pure host-side plans and little-endian wire records. Byte buffers may be
 * unaligned. Typed arguments must be naturally aligned. Inputs and outputs
 * must be disjoint. Failure returns false or 0 and leaves outputs untouched.
 * All DMA addresses are device-visible. Wire format checks cannot establish
 * ownership, SMMU mappings or cache visibility.
 */
#define HES_WCN_PCI_HEADER_BYTES 64U
bool hes_wcn_pci_header(const uint8_t *cfg, size_t len);

/* Raw all-ones probe readback. High mask is ignored for a 32-bit BAR.
 * Restrict placement to the captured non-prefetchable endpoint window. */
struct hes_wcn_bar {
	uint32_t low, high, size;
	bool wide;
};
bool hes_wcn_bar0(uint32_t mask_low, uint32_t mask_high, uint64_t base,
                  struct hes_wcn_bar *out);

enum hes_wcn_atu_direction { HES_WCN_OUTBOUND, HES_WCN_INBOUND };
enum hes_wcn_atu_type { HES_WCN_MEM = 0, HES_WCN_CFG0 = 4 };
struct hes_wcn_atu {
	uint32_t offset;                 /* relative to the unrolled iATU base */
	uint32_t ctrl1, ctrl2;           /* +0x00, +0x04 (enable last) */
	uint32_t base_low, base_high;    /* +0x08, +0x0c */
	uint32_t limit;                  /* +0x10, inclusive lower limit word */
	uint32_t target_low, target_high; /* +0x14, +0x18 */
};
/* Outbound source = CPU, inbound source = PCI. Address match only.
 * CFG0 target = RID << 16. Region availability must be probed separately. */
bool hes_wcn_iatu(enum hes_wcn_atu_direction dir, uint32_t region,
                  enum hes_wcn_atu_type type, uint64_t source, uint64_t target,
                  uint64_t bytes, struct hes_wcn_atu *out);

/* Conservative PCI DMA geometry check, excluding IPA. Reserve MSI separately. */
bool hes_wcn_iova_span(uint64_t addr, uint64_t bytes);

enum hes_wcn_mhi_state {
	HES_MHI_RESET = 0, HES_MHI_READY = 1, HES_MHI_M0 = 2, HES_MHI_M1 = 3,
	HES_MHI_M2 = 4, HES_MHI_M3 = 5, HES_MHI_M3_FAST = 6, HES_MHI_BHI = 7,
	HES_MHI_SYS_ERR = 0xff
};
bool hes_wcn_mhi_state(uint32_t status, enum hes_wcn_mhi_state *out);

#define HES_MHI_TRE_BYTES      16U
#define HES_MHI_CHANNEL_BYTES  44U
#define HES_MHI_IPCR_TX        20U
#define HES_MHI_IPCR_RX        21U
#define HES_MHI_IPCR_ENTRIES   64U
#define HES_MHI_IPCR_ER        1U
#define HES_MHI_CHAIN          (1U << 0)
#define HES_MHI_IEOB           (1U << 8)
#define HES_MHI_IEOT           (1U << 9)
#define HES_MHI_BEI            (1U << 10)

struct hes_wcn_ring {
	uint64_t base;
	uint32_t entries; /* power of two, base aligned to entries * 16 */
	uint32_t rp, wp;  /* indices, not byte offsets */
};
struct hes_wcn_post {
	uint64_t slot, doorbell; /* old and new WP addresses */
	uint32_t next_wp;
};
/* Plan one producer step leaving one slot free. Does not mutate the ring. */
bool hes_wcn_mhi_post(const struct hes_wcn_ring *ring, struct hes_wcn_post *out);
/* CHDBOFF or ERDBOFF plus 8 * index. Count comes from controller limits. */
bool hes_wcn_mhi_db_offset(uint32_t table, uint32_t index, uint32_t count,
                           uint32_t bar_size, uint32_t *out);
/* Initial, enabled, empty IPCR channel context for the WCN7850 profile. */
bool hes_wcn_mhi_channel(uint8_t *dst, size_t cap, uint32_t channel,
                         const struct hes_wcn_ring *ring);
bool hes_wcn_mhi_tre(uint8_t *dst, size_t cap, uint64_t dma, size_t bytes,
                     uint32_t flags);
enum hes_wcn_mhi_cmd { HES_MHI_RESET_CH = 16, HES_MHI_STOP_CH, HES_MHI_START_CH };
bool hes_wcn_mhi_cmd(uint8_t *dst, size_t cap, uint32_t channel,
                     enum hes_wcn_mhi_cmd cmd);

/* BHI image (or BHIe vector table) register values, not a prefix on the file. */
struct hes_wcn_bhi {
	uint32_t addr_low, addr_high, size, sequence;
};
#define HES_BHI_CHUNK_BYTES 0x80000U
#define HES_BHIE_VEC_BYTES  16U
bool hes_wcn_bhi_image(uint64_t dma, uint64_t bytes, uint32_t sequence,
                       struct hes_wcn_bhi *out);
/* Contiguous, page-aligned image IOVA. Return vector table byte length. */
size_t hes_wcn_bhie_vectors(uint8_t *dst, size_t cap, uint64_t dma,
                            uint64_t image_bytes);

#define HES_QRTR_HEADER_BYTES 32U
#define HES_QRTR_V2_HEADER_BYTES 16U
#define HES_QRTR_CTRL_PORT    UINT32_C(0xfffffffe)
enum hes_wcn_qrtr_type {
	HES_QRTR_DATA = 1, HES_QRTR_HELLO, HES_QRTR_BYE, HES_QRTR_NEW_SERVER,
	HES_QRTR_DEL_SERVER, HES_QRTR_DEL_CLIENT, HES_QRTR_RESUME_TX,
	HES_QRTR_EXIT, HES_QRTR_PING, HES_QRTR_NEW_LOOKUP, HES_QRTR_DEL_LOOKUP
};
struct hes_wcn_qrtr {
	uint32_t type, src_node, src_port, dst_node, dst_port;
	bool confirm_rx;
	const uint8_t *payload;
	size_t len;
};
/* Transmit v1; receive v1 or the compact v2 header (wire version byte 3),
 * including bounded optional header bytes and legacy destination control
 * ports. Exactly one datagram including four-byte payload padding. Decode
 * borrows the unpadded payload. Encode returns total padded length. A payload
 * already at dst + HES_QRTR_HEADER_BYTES is permitted for in-place framing. */
size_t hes_wcn_qrtr_encode(uint8_t *dst, size_t cap, const struct hes_wcn_qrtr *pkt);
bool hes_wcn_qrtr_decode(const uint8_t *src, size_t len, struct hes_wcn_qrtr *out);

enum hes_wcn_h4_type {
	HES_H4_CMD = 1, HES_H4_ACL = 2, HES_H4_SCO = 3, HES_H4_EVT = 4
};
struct hes_wcn_h4 {
	uint8_t type;
	uint16_t field; /* opcode, handle with flags, or event code */
	const uint8_t *payload;
	size_t len;
};
/* H4 stream. Size needs only the header. Decode requires the entire first
 * frame, borrows its payload and returns consumed bytes. Encode returns bytes. */
size_t hes_wcn_h4_size(const uint8_t *src, size_t len);
size_t hes_wcn_h4_decode(const uint8_t *src, size_t len, struct hes_wcn_h4 *out);
size_t hes_wcn_h4_encode(uint8_t *dst, size_t cap, const struct hes_wcn_h4 *pkt);
size_t hes_wcn_h4_reset(uint8_t *dst, size_t cap);
size_t hes_wcn_h4_read_version(uint8_t *dst, size_t cap);

#ifdef __cplusplus
}
#endif
#endif
