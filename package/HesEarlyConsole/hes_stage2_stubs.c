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

/* Display / GPU / sleep state flags. */
volatile uint32_t native_external_display_active = 0U;
#if !defined(XNU_BALDUR_SOURCE_STORAGE) && !defined(XNU_BALDUR_MACOS27_SERVICES)
volatile int native_gpu_addon_stage = 0;
#endif
volatile uint32_t native_legacy_panel_off = 0U;
volatile uint32_t sheng_system_sleeping = 0U;

/* Verified-root state flags (provided by BaldurSourceStorage when enabled; NODEV == -1). */
#if !defined(XNU_BALDUR_SOURCE_STORAGE) || !XNU_BALDUR_SOURCE_STORAGE
volatile int native_owner_root_accepted = 0;
volatile int32_t native_owner_root_mount_device = -1;
#endif

/* Forwarders for BaldurMacos27Services USB CDC status hooks. */
#if defined(XNU_HES_USB_CDC) && XNU_HES_USB_CDC
extern int hes_usb_cdc_ready(void);
extern const char *hes_usb_cdc_error(void);
#endif

int baldur_usb_cdc_ready(void);
const char *baldur_usb_cdc_error(void);

int
baldur_usb_cdc_ready(void)
{
#if defined(XNU_HES_USB_CDC) && XNU_HES_USB_CDC
	return hes_usb_cdc_ready();
#else
	return 0;
#endif
}

const char *
baldur_usb_cdc_error(void)
{
#if defined(XNU_HES_USB_CDC) && XNU_HES_USB_CDC
	return hes_usb_cdc_error();
#else
	return "disabled";
#endif
}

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
