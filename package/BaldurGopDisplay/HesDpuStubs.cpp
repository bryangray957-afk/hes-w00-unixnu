// SPDX-License-Identifier: BSD-2-Clause-Patent
/*
 * HES-W00 Stage 3B.2 pure-GOP stubs for optional Baldur DPU v13.0, backlight,
 * overlay, and touch keyboard hooks referenced by BaldurGopDisplay.
 *
 * Forces Write-Combine 0xFC800000 GOP scanout with zero DPU/backlight/touch
 * hardware accesses. Weak symbols in GopDisplaySupport.cpp
 * (baldur_backlight_power, sheng_dpu_vblank_*, sheng_display_standby_*),
 * NativeUfs.cpp globals (native_ufs_dpu_state, native_ufs_dpu_map), and
 * NativeLegacyDisplay.cpp (native_legacy_panel_off) are intentionally NOT
 * defined here.
 */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "../BaldurDpuDisplay/BaldurDpuDisplay.h"
#include "../BaldurDpuDisplay/BaldurDpuProto.h"
#include "../BaldurUsbDp/BaldurUsbDp.h"

class IOMemoryDescriptor;

extern "C" {

#if !defined(XNU_HES_DPU_DISPLAY) || !XNU_HES_DPU_DISPLAY
bool baldur_dpu_direct_start(uint64_t, uint32_t, uint32_t, uint32_t, uint32_t)
{
	return false;
}

bool baldur_dpu_flip(uint32_t, uint32_t)
{
	return false;
}

bool baldur_dpu_flush_pending(uint32_t *raw_flush)
{
	if (raw_flush) {
		*raw_flush = 0U;
	}
	return false;
}

bool baldur_dpu_faulted(void)
{
	return false;
}

uint32_t baldur_dpu_vig0_addr(void)
{
	return 0U;
}

uint32_t baldur_dpu_panel_iova(void)
{
	return 0U;
}

uint32_t baldur_dpu_panel_epoch(void)
{
	return 0U;
}

uint32_t baldur_dpu_panel_stride(void)
{
	return 0U;
}

bool baldur_dpu_dfps_ready(void)
{
	return false;
}

uint32_t baldur_dpu_dfps_gen(void)
{
	return 0U;
}

uint32_t baldur_dpu_dfps_rollbacks(void)
{
	return 0U;
}

int baldur_dpu_refresh_set_ex(uint32_t, bool)
{
	return -1;
}

bool baldur_dpu_pacing_vote(void (*)(void))
{
	return false;
}

bool baldur_dpu_vig_window(uint64_t, uint32_t)
{
	return false;
}

int baldur_dpu_sample_vig(uint32_t, uint32_t, uint32_t, uint32_t *addr)
{
	if (addr) {
		*addr = 0U;
	}
	return 0;
}

size_t baldur_dpu_format_diag(char *buf, size_t cap)
{
	if (buf && cap) {
		buf[0] = '\0';
	}
	return 0;
}

size_t baldur_dpu_format_panel(char *buf, size_t cap, uint64_t, uint32_t, uint32_t, bool)
{
	if (buf && cap) {
		buf[0] = '\0';
	}
	return 0;
}

size_t baldur_dpu_format_route(char *buf, size_t cap)
{
	if (buf && cap) {
		buf[0] = '\0';
	}
	return 0;
}

size_t baldur_dpu_format_overlay(char *buf, size_t cap)
{
	if (buf && cap) {
		buf[0] = '\0';
	}
	return 0;
}

bool baldur_dpu_overlay_ready(void)
{
	return false;
}

bool baldur_dpu_overlay_present(const struct baldur_dpu_overlay *)
{
	return false;
}

bool baldur_dpu_overlay_disable(void)
{
	return true;
}

bool baldur_dpu_layers_caps(struct baldur_dpu_layer_caps *out)
{
	if (out) {
		*out = {};
	}
	return false;
}

int baldur_dpu_layers_enable_get(void)
{
	return 0;
}

bool baldur_dpu_layers_probe_pipes(const uint64_t *, uint32_t)
{
	return false;
}

int baldur_dpu_layers_try_present(const struct baldur_dpu_layer_req *, unsigned)
{
	return -1;
}

bool baldur_dpu_layers_disable(void)
{
	return true;
}

bool baldur_dpu_int_smmu_acquire(void)
{
	return false;
}

void baldur_dpu_int_smmu_release(void)
{
}

bool baldur_dpu_int_slot_map(unsigned, unsigned, const uint64_t *, uint32_t, uint32_t *out_iova)
{
	if (out_iova) {
		*out_iova = 0U;
	}
	return false;
}

void baldur_dpu_int_slot_unmap(unsigned, unsigned)
{
}

void baldur_backlight_note_frame(void)
{
}
#endif /* !XNU_HES_DPU_DISPLAY */

bool baldur_dpu_plan_layers(const struct baldur_dpu_layer_req *, unsigned, bool, bool, bool,
                            struct baldur_dpu_scene_plan *out)
{
	if (out) {
		*out = {};
	}
	return false;
}

unsigned baldur_overlay_take_test(void)
{
	return 0U;
}

bool baldur_touch_keyboard_visible(void)
{
	return false;
}

uint32_t baldur_touch_keyboard_overlay(volatile void *, uint32_t)
{
	return 0U;
}

/* Deferred UFS-DPU, external DP, DPU helper, and A840 display stubs
 * (required for Mach-O static chained-fixup kernel linking). */
#if !defined(XNU_HES_DPU_DISPLAY) || !XNU_HES_DPU_DISPLAY
volatile uint32_t native_ufs_dpu_state = 0U;

uint32_t native_ufs_dpu_map(unsigned, const uint64_t *, unsigned)
{
	return 0U;
}

void baldur_dpu_display_init(void)
{
}
#endif /* !XNU_HES_DPU_DISPLAY */

bool baldur_dpu_ext_smmu_zc_ready(void)
{
	return false;
}

#if !defined(XNU_HES_DPU_DISPLAY) || !XNU_HES_DPU_DISPLAY
size_t baldur_dpu_format_layers(char *buf, size_t cap)
{
	if (buf && cap) {
		buf[0] = '\0';
	}
	return 0;
}

uint32_t baldur_dpu_live_hz(void)
{
	return 0U;
}
#endif /* !XNU_HES_DPU_DISPLAY */

bool baldur_external_attach(void)
{
	return false;
}

unsigned baldur_dp_desktop_snapshot(struct BaldurDpTiming *, unsigned *, uint8_t *, unsigned *)
{
	return 0U;
}

bool baldur_dp_external_blit(uint32_t, uint32_t,
                             int (*)(volatile void *, uint64_t, uint64_t, uint32_t, uint32_t, void *),
                             void *)
{
	return false;
}

bool baldur_dp_external_clean_zc(const void *, unsigned, bool, unsigned *, bool *)
{
	return false;
}

bool baldur_dp_external_flush(const void *, unsigned, unsigned *, bool *)
{
	return false;
}

uint64_t baldur_dp_external_latched_seq(void)
{
	return 0ULL;
}

bool baldur_dp_external_pacing(void)
{
	return false;
}

bool baldur_dp_external_present(const void *, uint64_t, uint32_t, uint32_t, uint32_t)
{
	return false;
}

bool baldur_dp_external_present_zc(void *, uint64_t, uint64_t, uint32_t, uint32_t, uint32_t)
{
	return false;
}

bool baldur_dp_external_scale(const void *, uint64_t, uint32_t, uint32_t, uint32_t,
                              const uint32_t *, const uint32_t *)
{
	return false;
}

bool baldur_dp_external_slot_ready(void)
{
	return false;
}

uint64_t baldur_dp_external_submit_seq(void)
{
	return 0ULL;
}

int baldur_dp_flush_pinned(const uint32_t *, unsigned, unsigned)
{
	return 0;
}

unsigned baldur_dp_gpu_acquire(uint64_t, uint32_t *)
{
	return 0U;
}

void baldur_dp_gpu_finish(uint64_t, int)
{
}

bool baldur_dp_is_ready(void)
{
	return false;
}

void baldur_dp_mirror_blank(void)
{
}

void baldur_dp_mirror_offer(const void *, uint64_t, uint32_t, uint32_t, uint32_t)
{
}

bool baldur_dp_mirror_wants_frame(void)
{
	return false;
}

IOMemoryDescriptor *baldur_dp_scanout_memory(void)
{
	return nullptr;
}

bool baldur_dp_set_mode(const struct BaldurDpTiming *, bool)
{
	return false;
}

#if !defined(XNU_BALDUR_A840) || !XNU_BALDUR_A840
int baldur_a840_drag_sample(uint64_t, uint64_t, uint32_t *, uint64_t *)
{
	return -1;
}

int baldur_a840_frame_fence(const uint32_t *, unsigned, uint32_t *, uint32_t *, uint32_t *)
{
	return 0;
}

bool baldur_a840_frame_fences_enabled(void)
{
	return false;
}

void baldur_a840_kick_display(void)
{
}

void baldur_a840_observe_source(uint64_t, uint64_t, uint64_t)
{
}

bool baldur_a840_writers_enabled(void)
{
	return false;
}
#endif

} // extern "C"
