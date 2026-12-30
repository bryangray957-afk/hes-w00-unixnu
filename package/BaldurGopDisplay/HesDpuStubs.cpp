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

extern "C" {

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

bool baldur_dpu_plan_layers(const struct baldur_dpu_layer_req *, unsigned, bool, bool, bool,
                            struct baldur_dpu_scene_plan *out)
{
	if (out) {
		*out = {};
	}
	return false;
}

void baldur_backlight_note_frame(void)
{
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

} // extern "C"
