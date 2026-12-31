/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#ifndef HES_WCD939X_PROTO_H
#define HES_WCD939X_PROTO_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Normalized, previously captured codec identity. Model digits in hex,
 * revision = major << 8 | minor. Neither field is a GENI or SWR version. */
struct hes_wcd939x_identity {
	uint32_t device_id;
	uint32_t revision;
};

/* HES channel maps use zero-based codec ports and one-based master ports.
 * Masks combine the channels routed between the same pair of ports. */
struct hes_wcd939x_port {
	uint8_t codec_port, master_port, codec_mask, master_mask;
};

struct hes_wcd939x_link {
	uint32_t base;
	uint32_t master_revision;
	uint64_t device_id; /* raw enumerator order, as in the board DT */
	const struct hes_wcd939x_port *ports;
	size_t port_count;
};

struct hes_wcd939x_snapshot {
	uint32_t bus, addr;
	/* Independent observations. NULL means unsampled, never assume presence. */
	const struct hes_wcd939x_identity *codec;
	const struct hes_wcd939x_link *rx, *tx;
};

/* Read only the master's existing enumeration. The callback must check
 * LPASS clocks before each load and fail on an inaccessible register. */
typedef bool (*hes_wcd939x_read32)(void *ctx, uint32_t offset, uint32_t *value);
bool hes_wcd939x_read_link(uint32_t base, hes_wcd939x_read32 read32, void *ctx,
                          struct hes_wcd939x_link *out);
bool hes_wcd939x_snapshot_valid(const struct hes_wcd939x_snapshot *snapshot);

/* Required length excluding NUL, zero on invalid input. A nonempty buffer
 * is always terminated. A return >= capacity indicates truncation. */
size_t hes_wcd939x_format(const struct hes_wcd939x_snapshot *snapshot,
                         char *dst, size_t capacity);

#ifdef __cplusplus
}
#endif
#endif
