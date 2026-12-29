/* SPDX-License-Identifier: BSD-2-Clause-Patent */
/*
 * HES-W00 Stage 2 static kernel link stubs.
 *
 * Supplies default definitions for optional storage, GPU, display-sleep,
 * exit-trace, and PSCI sleep/idle hooks referenced by ArmCpu and the macOS 27.3
 * XNU patches during Stage 2 RAM-only bring-up (when those subsystems are off).
 */

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include <pexpert/pexpert.h>

/* ArmCpu optional platform sleep / PSCI idle hooks (disabled in Stage 2). */
void (*arm64_platform_sleep_hook)(boolean_t boot_cpu) = NULL;
boolean_t (*arm64_platform_idle_enter_hook)(
    cpu_id_t cpu_id,
    boolean_t no_local_timer,
    boolean_t (*migrate_local_timers)(void)) = NULL;
void (*arm64_platform_idle_resume_hook)(cpu_id_t cpu_id) = NULL;

/* Display / GPU / sleep state flags (disabled in Stage 2). */
volatile uint32_t native_external_display_active = 0U;
volatile int native_gpu_addon_stage = 0;
volatile uint32_t native_legacy_panel_off = 0U;
volatile uint32_t sheng_system_sleeping = 0U;

/* Verified-root state flags (storage off in Stage 2; NODEV == -1). */
volatile int native_owner_root_accepted = 0;
volatile int32_t native_owner_root_mount_device = -1;

/* Optional exit trace and GPU render activity callbacks. */
void native_exit_trace(int pid, const char *name, int status);
bool sheng_sched_has_active_gpu_render(void);

void
native_exit_trace(int pid, const char *name, int status)
{
	(void)pid;
	(void)name;
	(void)status;
}

bool
sheng_sched_has_active_gpu_render(void)
{
	return false;
}
