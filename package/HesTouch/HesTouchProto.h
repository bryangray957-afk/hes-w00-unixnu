/* SPDX-License-Identifier: BSD-2-Clause-Patent */
/*
 * Honor WIN Tablet (HES-W00 / HNHES-Q, SM8850P) touchscreen (THESCI1500)
 * pure freestanding C11 wire protocol, HID encoding, dark-screen gates and
 * DMA planning helpers. Nothing in the first part touches hardware, so all of
 * it runs in tests/test_hes_touch_proto.c on a build host.
 */
#ifndef HES_TOUCH_PROTO_H
#define HES_TOUCH_PROTO_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "../BaldurMacos27Services/HesAppsSmmuResources.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ---- Wire framing ---- */
#define HES_TOUCH_FRAME_MAX             8192U
#define HES_TOUCH_FRAME_MIN             20U
#define HES_TOUCH_HEADER_BYTES          16U
#define HES_TOUCH_READ_OVERHEAD         8U   /* F1, BE32 address, 3 x FF */
#define HES_TOUCH_WRITE_OVERHEAD        5U   /* F0, BE32 address */
#define HES_TOUCH_WIRE_MAX              (HES_TOUCH_FRAME_MAX + HES_TOUCH_READ_OVERHEAD)
#define HES_TOUCH_SPI_MAX_HZ            10000000U

#define HES_TOUCH_ADDR_VERSION          0x10014U
#define HES_TOUCH_ADDR_INFO             0x10070U
#define HES_TOUCH_ADDR_COMMAND          0x10174U
#define HES_TOUCH_ADDR_COMMAND_ALT      0x10274U
#define HES_TOUCH_ADDR_FRAME            0x1058cU
#define HES_TOUCH_ADDR_FRAME_ALT        0x10474U
#define HES_TOUCH_VERSION_BYTES         28U
#define HES_TOUCH_INFO_MIN              14U
#define HES_TOUCH_INFO_MAX              1024U
#define HES_TOUCH_MAILBOX_BYTES         16U

#define HES_TOUCH_OP_PREPARE            0xB5U
#define HES_TOUCH_OP_SCAN               0xA5U
#define HES_TOUCH_OP_REPORT             0x90U

/* ---- Sensor and coordinates ---- */
#define HES_TOUCH_COLS                  28U  /* panel X */
#define HES_TOUCH_ROWS                  44U  /* panel Y */
#define HES_TOUCH_CELLS                 (HES_TOUCH_COLS * HES_TOUCH_ROWS)
#define HES_TOUCH_SELF_LINES            72U
#define HES_TOUCH_MUTUAL_OFFSET         12U
#define HES_TOUCH_SELF_OFFSET           14U
#define HES_TOUCH_X_MAX                 23039U /* 1440 px x 16 */
#define HES_TOUCH_Y_MAX                 36863U /* 2304 px x 16 */
#define HES_TOUCH_CONTACTS              10U

/* ---- HID ---- */
#define HES_TOUCH_REPORT_BYTES          64U
#define HES_TOUCH_REPORT_ID             1U
#define HES_TOUCH_FLAGS_DOWN            0x07U /* tip, in range, confidence */
#define HES_TOUCH_FLAGS_LIFT            0x04U /* confidence only */
#define HES_TOUCH_DESCRIPTOR_MAX        640U

unsigned hes_touch_build_read(uint8_t *tx, size_t cap, uint32_t address, unsigned bytes);
unsigned hes_touch_build_write(uint8_t *tx, size_t cap, uint32_t address,
                               const uint8_t mailbox[HES_TOUCH_MAILBOX_BYTES]);

/* ---- Version and info records ---- */
enum hes_touch_version_status {
	HES_TOUCH_VERSION_OK = 0,
	HES_TOUCH_VERSION_BAD_SUM,
	HES_TOUCH_VERSION_ALL_ZERO, /* MISO low: controller unpowered or held in reset */
	HES_TOUCH_VERSION_ALL_ONES, /* MISO floating high */
};

struct hes_touch_version {
	uint32_t frame_address;
	uint32_t command_address;
	uint8_t  variant; /* record byte 6 */
};

enum hes_touch_version_status hes_touch_parse_version(const uint8_t record[HES_TOUCH_VERSION_BYTES],
                                                      struct hes_touch_version *out);
unsigned hes_touch_info_length(const uint8_t *data, size_t bytes);
bool     hes_touch_info_valid(const uint8_t *data, size_t bytes);
bool     hes_touch_info_has_address(const uint8_t *data, size_t bytes, uint32_t address);

/* ---- Command mailbox ---- */
enum hes_touch_ack {
	HES_TOUCH_ACK_OK = 0,
	HES_TOUCH_ACK_PENDING,
	HES_TOUCH_ACK_BUSY,
	HES_TOUCH_ACK_REFUSED, /* refused, or an echo of some other command */
};

uint8_t hes_touch_op_value(uint8_t op);
void    hes_touch_build_mailbox(uint8_t mailbox[HES_TOUCH_MAILBOX_BYTES], uint8_t op, uint8_t value);
enum hes_touch_ack hes_touch_check_ack(const uint8_t reply[HES_TOUCH_MAILBOX_BYTES],
                                       uint8_t op, uint8_t value);

/* ---- Frames ---- */
struct hes_touch_header {
	uint16_t length;
	uint16_t next;
	uint8_t  blocks;
};

struct hes_touch_frame {
	struct hes_touch_header header;
	const uint8_t *mutual; /* HES_TOUCH_CELLS LE16 cells, x * 44 + y; NULL when absent */
	const uint8_t *self;   /* HES_TOUCH_SELF_LINES LE16 lines; NULL when absent */
	uint8_t mutual_bank;   /* low bit of the block ID */
	uint8_t self_bank;
};

bool hes_touch_parse_header(const uint8_t *data, size_t bytes, struct hes_touch_header *out);
bool hes_touch_parse_frame(const uint8_t *data, size_t bytes, struct hes_touch_frame *out);

/* ---- Coordinate mapping ---- */
struct hes_touch_map {
	uint8_t land;   /* 0 portrait, 1 or 3 as in tb-land */
	uint8_t orient; /* bit 0 flip X, bit 1 flip Y, bit 2 swap axes (applied first) */
};

void     hes_touch_map_init(struct hes_touch_map *m, uint32_t tb_land, uint32_t fb_gpu, uint32_t orient);
uint16_t hes_touch_map_x_max(const struct hes_touch_map *m);
uint16_t hes_touch_map_y_max(const struct hes_touch_map *m);
void     hes_touch_map_point(const struct hes_touch_map *m, uint16_t px, uint16_t py,
                             uint16_t *x, uint16_t *y);

/* ---- Contacts and HID reports ---- */
struct hes_touch_contact {
	uint8_t  id; /* 0..9 */
	uint16_t x;
	uint16_t y;
};

struct hes_touch_contacts {
	unsigned count;
	struct hes_touch_contact contact[HES_TOUCH_CONTACTS];
};

struct hes_touch_packet {
	unsigned live;
	unsigned lifts;
	struct hes_touch_contact entry[HES_TOUCH_CONTACTS]; /* live entries first, then lifts */
};

bool hes_touch_contacts_valid(const struct hes_touch_contacts *c);
/* Combine what the host last saw with the current contacts. Every lift goes out
 * exactly once at its last position; contacts that do not fit beside pending
 * lifts wait for the next frame. *next becomes the new *previous only after the
 * report was accepted. */
bool hes_touch_prepare_packet(const struct hes_touch_contacts *previous,
                              const struct hes_touch_contacts *current,
                              struct hes_touch_contacts *next, struct hes_touch_packet *packet);
void hes_touch_encode_report(const struct hes_touch_packet *packet, uint16_t scan_time,
                             uint8_t report[HES_TOUCH_REPORT_BYTES]);
size_t hes_touch_build_descriptor(uint8_t *out, size_t cap, uint32_t x_max, uint32_t y_max);

/* ---- Panel gate: owned by HesDcsBacklight.cpp, all calls under its IOLock ----
 * Inline so the display archive never depends on the touch archive.
 * Zero-initialised state means a lit panel. */
#define HES_PANEL_RESTORE_TRIES         10U
#define HES_PANEL_RESTORE_MS            350U

struct hes_panel_gate {
	uint32_t generation;    /* newest request */
	uint32_t blank_gen;     /* newest blank request */
	uint32_t done_gen;      /* newest finished request */
	uint32_t tries;         /* restore retries since the last outside request */
	uint16_t level;         /* level of the newest request */
	bool     sync;
	bool     pending;
	bool     dark;          /* what touch must assume */
	bool     unlit;         /* what the panel was last told, or may have been told */
	bool     done_ok;
};

struct hes_panel_request {
	uint32_t generation;
	uint16_t level;
	bool     sync;
};

static inline bool
hes_panel_gate_newer(uint32_t a, uint32_t b)
{
	return (int32_t)(a - b) > 0;
}

static inline uint32_t
hes_panel_gate_request(struct hes_panel_gate *g, uint16_t level, bool sync)
{
	g->generation++;
	g->level = level;
	g->sync = sync;
	g->pending = true;
	g->tries = 0U;
	if (level == 0U) {
		g->blank_gen = g->generation;
		g->dark = true;
	}
	return g->generation;
}

static inline bool
hes_panel_gate_take(struct hes_panel_gate *g, struct hes_panel_request *out)
{
	if (!g->pending) {
		return false;
	}
	g->pending = false;
	out->generation = g->generation;
	out->level = g->level;
	out->sync = g->sync;
	return true;
}

static inline bool
hes_panel_gate_wants_retry(const struct hes_panel_gate *g)
{
	return g->unlit && g->level != 0U && !g->pending && !g->done_ok &&
	       g->done_gen == g->generation && g->tries < HES_PANEL_RESTORE_TRIES;
}

/* triggered: the brightness packet itself was started. Returns true when the
 * caller should arm a restore retry. */
static inline bool
hes_panel_gate_complete(struct hes_panel_gate *g, const struct hes_panel_request *req,
                        bool ok, bool triggered)
{
	if (req->level == 0U) {
		if (ok || triggered) {
			g->unlit = true;
		}
	} else if (ok) {
		g->unlit = false;
	}
	/* A blank requested after this send keeps the gate dark. */
	if (g->blank_gen == 0U || !hes_panel_gate_newer(g->blank_gen, req->generation)) {
		g->dark = g->unlit;
	}
	g->done_gen = req->generation;
	g->done_ok = ok;
	return hes_panel_gate_wants_retry(g);
}

static inline bool
hes_panel_gate_retry(struct hes_panel_gate *g)
{
	if (!hes_panel_gate_wants_retry(g)) {
		return false;
	}
	g->tries++;
	g->generation++;
	g->pending = true;
	return true;
}

/* ---- Touch gate: owned by the touch worker ---- */
#define HES_TOUCH_GATE_LIFT_FRAMES      4U

enum hes_touch_gate_action {
	HES_TOUCH_GATE_SWALLOW = 0,
	HES_TOUCH_GATE_PUBLISH,
	HES_TOUCH_GATE_WAKE, /* swallow, and ask for one wake */
};

struct hes_touch_gate {
	bool     dark;
	bool     down;     /* debounced: a finger is on the glass */
	bool     swallow;  /* this gesture never reaches macOS */
	bool     woke;     /* this gesture already used its wake request */
	unsigned quiet;
};

/* Returns true when the panel just went dark and contacts must be cancelled. */
bool hes_touch_gate_set_dark(struct hes_touch_gate *g, bool dark);
/* present: any raw signal; confirmed: at least one tracked contact;
 * settled: the tracker saw enough quiet frames since the last panel change. */
enum hes_touch_gate_action hes_touch_gate_frame(struct hes_touch_gate *g, bool present,
                                                bool confirmed, bool settled, bool wake_enabled);
/* The controller stopped sending frames, so nothing is on the glass. */
void hes_touch_gate_idle(struct hes_touch_gate *g);

/* ---- SPI source clock ---- */
#define HES_TOUCH_DFS_LEVELS            8U

struct hes_touch_clock {
	unsigned level;
	uint32_t source_hz;
	uint32_t actual_hz;
};

uint32_t hes_touch_dfs_rate(uint32_t cfg, uint32_t m, uint32_t n);
bool     hes_touch_pick_clock(const uint32_t rates[HES_TOUCH_DFS_LEVELS], unsigned oversampling,
                              uint32_t max_hz, struct hes_touch_clock *out);

/* ---- DMA outcome policy ---- */
#define HES_TOUCH_DMA_MAX_FAULTS        3U

enum hes_touch_dma_status {
	HES_TOUCH_DMA_STATUS_OK = 0,
	HES_TOUCH_DMA_STATUS_TIMEOUT,
	HES_TOUCH_DMA_STATUS_BUS_ERROR,
};

enum hes_touch_dma_verdict {
	HES_TOUCH_DMA_GOOD = 0,
	HES_TOUCH_DMA_RECOVER, /* drop this transfer and carry on */
	HES_TOUCH_DMA_HALT,    /* never start another transfer */
};

struct hes_touch_dma_result {
	enum hes_touch_dma_status status;
	uint32_t wanted;
	uint32_t moved; /* bytes the RX engine wrote; every transfer is full duplex */
	bool     engine_idle;
	bool     context_ok; /* the SMMU context is still ours and has no fault */
};

enum hes_touch_dma_verdict hes_touch_dma_judge(const struct hes_touch_dma_result *r,
                                               unsigned *consecutive_faults);

/* ---- Apps SMMU v500 planning ---- */
#define HES_TOUCH_SMMU_PA               0x15000000ULL
#define HES_TOUCH_SMMU_SIZE             0x00200000ULL
#define HES_TOUCH_SMMU_SID              0xA3U
#define HES_TOUCH_SMMU_ASID             0xA3U
#define HES_TOUCH_SMMU_MAX              128U

struct hes_touch_smmu_census {
	uint32_t cr0, id0, id1, id2;
	uint32_t smr[HES_TOUCH_SMMU_MAX];
	uint32_t s2cr[HES_TOUCH_SMMU_MAX];
	uint32_t sctlr[HES_TOUCH_SMMU_MAX];
};

struct hes_touch_smmu_geometry {
	uint32_t streams;
	uint32_t banks;
	uint32_t first_bank; /* banks below this are stage 2 only */
	uint32_t global_pages;
};

struct hes_touch_smmu_plan {
	uint32_t bank;
	uint32_t stream;
	bool     reuse_stream; /* firmware already had an exact entry for the SID */
};

enum hes_touch_smmu_refusal {
	HES_TOUCH_SMMU_OK = 0,
	HES_TOUCH_SMMU_DISABLED,
	HES_TOUCH_SMMU_UNSUPPORTED,
	HES_TOUCH_SMMU_GEOMETRY,
	HES_TOUCH_SMMU_AMBIGUOUS,
	HES_TOUCH_SMMU_NO_STREAM,
	HES_TOUCH_SMMU_NO_BANK,
	HES_TOUCH_SMMU_HELD,
};

enum hes_touch_smmu_refusal hes_touch_smmu_geometry(uint32_t cr0, uint32_t id0, uint32_t id1,
                                                    uint32_t id2, struct hes_touch_smmu_geometry *out);
enum hes_touch_smmu_refusal hes_touch_smmu_plan(const struct hes_touch_smmu_census *c, uint32_t sid,
                                                struct hes_touch_smmu_plan *out);
enum hes_touch_smmu_refusal hes_touch_smmu_plan_excluding(const struct hes_touch_smmu_census *c,
    uint32_t sid, const struct hes_apps_smmu_resources *, struct hes_touch_smmu_plan *out);

/* IOVA layout: unmapped pages on both sides of each buffer catch overruns. */
#define HES_TOUCH_IOVA_TX               0x10000000U
#define HES_TOUCH_IOVA_RX               0x10008000U
#define HES_TOUCH_DMA_PAGES             3U   /* 4 KiB pages per direction; 8200 bytes fit */
#define HES_TOUCH_DMA_BYTES             (HES_TOUCH_DMA_PAGES * 0x1000U)
#define HES_TOUCH_TABLE_PAGES           3U   /* L1, L2, L3 */
#define HES_TOUCH_TABLE_ENTRIES         512U

bool hes_touch_smmu_build_tables(uint64_t *tables[HES_TOUCH_TABLE_PAGES],
                                 const uint64_t table_pa[HES_TOUCH_TABLE_PAGES],
                                 const uint64_t tx_pa[HES_TOUCH_DMA_PAGES],
                                 const uint64_t rx_pa[HES_TOUCH_DMA_PAGES]);

/* ---- Kernel-only interface between the HesTouch translation units ---- */
#ifdef KERNEL
struct hes_touch_dma_config {
	volatile uint8_t *engine;  /* QUPv3 SE2 */
	volatile uint8_t *wrapper; /* QUPv3 wrapper */
	const uint32_t   *dfs_rates;
};

int  hes_touch_dma_start(const struct hes_touch_dma_config *config);
/* 0 on success; the payload is then at *payload until the next transfer. */
int  hes_touch_dma_read(uint32_t address, unsigned bytes, const uint8_t **payload);
int  hes_touch_dma_write(uint32_t address, const uint8_t mailbox[HES_TOUCH_MAILBOX_BYTES]);
bool hes_touch_dma_halted(void);
void hes_touch_dma_stop(void);
size_t hes_touch_dma_format(char *buf, size_t cap);

int  hes_touch_hid_start(const struct hes_touch_map *map);
int  hes_touch_hid_publish(const struct hes_touch_contacts *contacts, uint64_t timestamp);
int  hes_touch_hid_cancel(void);
void hes_touch_hid_poll_pairing(void);
void hes_touch_hid_wake(void);
#endif /* KERNEL */

#ifdef __cplusplus
}
#endif

#endif /* HES_TOUCH_PROTO_H */
