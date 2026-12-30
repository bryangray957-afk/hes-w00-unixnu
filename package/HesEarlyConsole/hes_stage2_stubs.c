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
#if !defined(XNU_HES_GOP_DISPLAY) || !XNU_HES_GOP_DISPLAY
volatile uint32_t native_legacy_panel_off = 0U;
#endif
volatile uint32_t sheng_system_sleeping = 0U;

/* Stage 3B.2 GPU bundle protection (defined in kern_exec.c by macos-gpu-bundles.patch)
 * and ANE scratch hook defaults. */
#if !defined(XNU_BALDUR_SOURCE_STORAGE) && !defined(XNU_BALDUR_MACOS27_SERVICES)
volatile int native_gpu_bundle_protected = 0;
volatile int native_gpu_bundle_protect_error = 0;
#endif
void *baldur_ane_scratch_call = NULL;
void *baldur_ane_scratch_drop = NULL;

void wuji_wifi_board_mac(uint8_t out[6]);

void
wuji_wifi_board_mac(uint8_t out[6])
{
	if (!out) {
		return;
	}
	/* Deterministic locally-administered HES-W00 MAC for en0 before Wi-Fi bring-up. */
	out[0] = 0x02U;
	out[1] = 0x48U;
	out[2] = 0x45U;
	out[3] = 0x53U;
	out[4] = 0x88U;
	out[5] = 0x50U;
}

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
#if !defined(XNU_BALDUR_MACOS27_SERVICES) || !XNU_BALDUR_MACOS27_SERVICES
void native_exit_trace(int pid, const char *name, int status);

void
native_exit_trace(int pid, const char *name, int status)
{
	(void)pid;
	(void)name;
	(void)status;
}
#endif

bool sheng_sched_has_active_gpu_render(void);

bool
sheng_sched_has_active_gpu_render(void)
{
	return false;
}

/* Deferred A840 GPU query/startup stubs (Stage 3B.2 uses SoftMetal). */
void native_baldur_a840_start(void);
void baldur_a840_try_native_once(void);
int baldur_a840_ready(void);
int baldur_a840_accel_ready(void);
uint32_t baldur_a840_chip_id(void);
uint32_t baldur_a840_issued(void);
uint32_t baldur_a840_retired(void);
uint32_t baldur_a840_prop_reads(void);

void native_baldur_a840_start(void) {}
void baldur_a840_try_native_once(void) {}
int baldur_a840_ready(void) { return 0; }
int baldur_a840_accel_ready(void) { return 0; }
uint32_t baldur_a840_chip_id(void) { return 0U; }
uint32_t baldur_a840_issued(void) { return 0U; }
uint32_t baldur_a840_retired(void) { return 0U; }
uint32_t baldur_a840_prop_reads(void) { return 0U; }

/* Deferred Stage 4 peripheral startup/helper stubs. */
void baldur_audio_start(void);
void baldur_bt_start(void);
void baldur_camera_start(void);
void baldur_cdsp_start(void);
size_t baldur_get_boot_reset_reason(char *buf, size_t cap);
size_t baldur_get_last_flight(char *buf, size_t cap);
void baldur_memlat_hint(int up);
void baldur_platform_ipc_start(void);
void baldur_touch_start(void);
void baldur_usb_dp_start(void);
void baldur_video_start(void);
int baldur_video_wait_boot_completion(uint32_t timeout_ms);
void baldur_wifi_start(void);
int baldur_ane_prepare_surface(void *client, void *args);

void baldur_audio_start(void) {}
void baldur_bt_start(void) {}
void baldur_camera_start(void) {}
void baldur_cdsp_start(void) {}
size_t baldur_get_boot_reset_reason(char *buf, size_t cap)
{
	if (buf && cap) {
		buf[0] = '\0';
	}
	return 0;
}
size_t baldur_get_last_flight(char *buf, size_t cap)
{
	if (buf && cap) {
		buf[0] = '\0';
	}
	return 0;
}
void baldur_memlat_hint(int up) { (void)up; }
void baldur_platform_ipc_start(void) {}
void baldur_touch_start(void) {}
void baldur_usb_dp_start(void) {}
void baldur_video_start(void) {}
int baldur_video_wait_boot_completion(uint32_t timeout_ms) { (void)timeout_ms; return 0; }
void baldur_wifi_start(void) {}
int baldur_ane_prepare_surface(void *client, void *args)
{
	(void)client;
	(void)args;
	return (int)0xe00002c7U; /* kIOReturnUnsupported */
}
