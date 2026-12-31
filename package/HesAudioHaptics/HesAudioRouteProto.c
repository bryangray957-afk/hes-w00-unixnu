/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#include "HesAudioRouteProto.h"

enum hes_audio_route_status hes_audio_route_check(enum hes_audio_route route,
                                                  const struct hes_audio_route_state *state)
{
	if (route == HES_AUDIO_ROUTE_FS192X_SPEAKER)
		return HES_AUDIO_ROUTE_BLOCKED_SAFETY;
	if (!state)
		return HES_AUDIO_ROUTE_INVALID;

	bool ready;
	switch (route) {
	case HES_AUDIO_ROUTE_USB_AUDIO:
		ready = state->usb_ready;
		break;
	case HES_AUDIO_ROUTE_BT_A2DP:
		ready = state->a2dp_ready;
		break;
	case HES_AUDIO_ROUTE_WCD939X_HEADPHONE:
		ready = state->wcd_headphone_ready && state->swr_rx_ready;
		break;
	default:
		return HES_AUDIO_ROUTE_INVALID;
	}
	if (state->blocked)
		return HES_AUDIO_ROUTE_BLOCKED_SAFETY;
	return ready ? HES_AUDIO_ROUTE_OK : HES_AUDIO_ROUTE_NOT_READY;
}

bool hes_pcm_format_valid(const struct hes_pcm_format *pcm)
{
	return pcm && pcm->rate_hz == 48000U && (pcm->bits == 16U || pcm->bits == 24U) &&
	       (pcm->channels == 1U || pcm->channels == 2U);
}

bool hes_swr_stream_valid(const struct hes_pcm_format *pcm, const struct hes_swr_dp *ports,
                          size_t port_count)
{
	if (!hes_pcm_format_valid(pcm) || !ports || !port_count || port_count > pcm->channels)
		return false;

	uint32_t remaining = (1U << pcm->channels) - 1U;
	uint32_t seen = 0;
	for (size_t i = 0; i < port_count; ++i) {
		const uint32_t port = ports[i].port, mask = ports[i].channel_mask;
		if (!port || port > 14U || (seen & (1U << port)) || !mask || (mask & ~remaining))
			return false;
		seen |= 1U << port;
		remaining &= ~mask;
	}
	return remaining == 0;
}

/* pos < capacity and frames <= capacity. Subtract at the boundary before
 * adding so even a UINT32_MAX-frame ring needs no wider intermediate. */
static uint32_t advance(uint32_t pos, uint32_t frames, uint32_t capacity)
{
	const uint32_t to_end = capacity - pos;
	return frames >= to_end ? frames - to_end : pos + frames;
}

static bool ring_valid(const struct hes_pcm_ring *ring)
{
	return ring && ring->capacity && ring->read_pos < ring->capacity &&
	       ring->used <= ring->capacity &&
	       ring->write_pos == advance(ring->read_pos, ring->used, ring->capacity);
}

enum hes_pcm_ring_status hes_pcm_produce(struct hes_pcm_ring *ring, uint32_t frames)
{
	if (!ring_valid(ring))
		return HES_PCM_RING_INVALID;
	if (frames > ring->capacity - ring->used)
		return HES_PCM_RING_OVERRUN;
	ring->write_pos = advance(ring->write_pos, frames, ring->capacity);
	ring->used += frames;
	return HES_PCM_RING_OK;
}

enum hes_pcm_ring_status hes_pcm_consume(struct hes_pcm_ring *ring, uint32_t frames)
{
	if (!ring_valid(ring))
		return HES_PCM_RING_INVALID;
	if (frames > ring->used)
		return HES_PCM_RING_UNDERRUN;
	ring->read_pos = advance(ring->read_pos, frames, ring->capacity);
	ring->used -= frames;
	return HES_PCM_RING_OK;
}
