/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#include "HesLpassClockProto.h"
#include "HesAudioHapticsHw.h"

bool hes_lpass_link_running(const struct hes_lpass_clocks *clocks, uint32_t base,
                            hes_lpass_read32 read32, void *ctx)
{
	if (!clocks || !read32 || clocks->swr_rx_cbcr == clocks->swr_tx_cbcr ||
	    (base != HES_WCD_SWR_RX_BASE && base != HES_WCD_SWR_TX_BASE))
		return false;

	const uint32_t gates[] = {
		clocks->aon_cbcr, clocks->core_cbcr,
		base == HES_WCD_SWR_RX_BASE ? clocks->swr_rx_cbcr : clocks->swr_tx_cbcr
	};
	/* Even a missing last branch must prevent the first load. One CBCR
	 * cannot serve as evidence for two independent gates. */
	for (unsigned i = 0; i < sizeof(gates) / sizeof(gates[0]); ++i) {
		if (!gates[i] || gates[i] == UINT32_MAX || (gates[i] & 3U))
			return false;
		for (unsigned j = 0; j < i; ++j)
			if (gates[i] == gates[j])
				return false;
	}
	for (unsigned i = 0; i < sizeof(gates) / sizeof(gates[0]); ++i) {
		uint32_t value = UINT32_MAX;
		if (!read32(ctx, gates[i], &value) || value == UINT32_MAX ||
		    (value & HES_AUDIO_GCC_CLK_OFF))
			return false;
	}
	return true;
}
