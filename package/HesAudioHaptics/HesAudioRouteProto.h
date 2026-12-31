/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#ifndef HES_AUDIO_ROUTE_PROTO_H
#define HES_AUDIO_ROUTE_PROTO_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum hes_audio_route {
	HES_AUDIO_ROUTE_USB_AUDIO = 1,
	HES_AUDIO_ROUTE_BT_A2DP,
	HES_AUDIO_ROUTE_WCD939X_HEADPHONE,
	HES_AUDIO_ROUTE_FS192X_SPEAKER
};

enum hes_audio_route_status {
	HES_AUDIO_ROUTE_OK,
	HES_AUDIO_ROUTE_INVALID,
	HES_AUDIO_ROUTE_BLOCKED_SAFETY,
	HES_AUDIO_ROUTE_NOT_READY
};

/* Caller-supplied evidence for planning only. A block takes precedence
 * over readiness. There is no speaker readiness state. */
struct hes_audio_route_state {
	bool usb_ready, a2dp_ready;
	bool wcd_headphone_ready, swr_rx_ready;
	bool blocked;
};

enum hes_audio_route_status hes_audio_route_check(enum hes_audio_route route,
                                                  const struct hes_audio_route_state *state);

struct hes_pcm_format {
	uint32_t rate_hz, bits, channels;
};

/* One-based SoundWire master data ports. Masks assign logical PCM
 * channels, each exactly once across all ports of the stream. */
struct hes_swr_dp {
	uint32_t port, channel_mask;
};

bool hes_pcm_format_valid(const struct hes_pcm_format *pcm);
bool hes_swr_stream_valid(const struct hes_pcm_format *pcm, const struct hes_swr_dp *ports,
                          size_t port_count);

/* All units are frames. Start with a nonzero capacity and other fields
 * zero. Full and empty have equal cursors. Errors leave state unchanged. */
struct hes_pcm_ring {
	uint32_t capacity, read_pos, write_pos, used;
};

enum hes_pcm_ring_status {
	HES_PCM_RING_OK,
	HES_PCM_RING_INVALID,
	HES_PCM_RING_UNDERRUN,
	HES_PCM_RING_OVERRUN
};

enum hes_pcm_ring_status hes_pcm_produce(struct hes_pcm_ring *ring, uint32_t frames);
enum hes_pcm_ring_status hes_pcm_consume(struct hes_pcm_ring *ring, uint32_t frames);

#ifdef __cplusplus
}
#endif
#endif
