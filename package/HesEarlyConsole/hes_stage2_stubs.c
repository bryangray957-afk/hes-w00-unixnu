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
int (*baldur_c4_wait)(unsigned) = NULL;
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
#if !defined(XNU_BALDUR_A840) || !XNU_BALDUR_A840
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
#endif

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

#if !defined(XNU_HES_AUDIO_HAPTICS) || !XNU_HES_AUDIO_HAPTICS
void baldur_audio_start(void) {}
#endif
#if !defined(XNU_HES_WIRELESS) || !XNU_HES_WIRELESS
void baldur_bt_start(void) {}
#endif
#if !defined(XNU_HES_CAMERA) || !XNU_HES_CAMERA
void baldur_camera_start(void) {}
#endif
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
#if !defined(XNU_HES_POWER) || !XNU_HES_POWER
void baldur_platform_ipc_start(void) {}
#endif
#if !defined(XNU_HES_TOUCH) || !XNU_HES_TOUCH
void baldur_touch_start(void) {}
#endif /* !XNU_HES_TOUCH */
#if !defined(XNU_HES_USB_HOST) || !XNU_HES_USB_HOST
void baldur_usb_dp_start(void) {}
#endif
void baldur_video_start(void) {}
int baldur_video_wait_boot_completion(uint32_t timeout_ms) { (void)timeout_ms; return 0; }
#if !defined(XNU_HES_WIRELESS) || !XNU_HES_WIRELESS
void baldur_wifi_start(void) {}
#endif
int baldur_ane_prepare_surface(void *client, void *args)
{
	(void)client;
	(void)args;
	return (int)0xe00002c7U; /* kIOReturnUnsupported */
}

/* Optional Stage 4B+ platform/DPU/touch/camera/video hooks referenced as
 * weak_import by BaldurArmCpu and BaldurA840 (required for static arm64e
 * chained-fixup linking when those subsystems are not yet linked). */
void baldur_cpufreq_vm(bool active);
#if !defined(XNU_HES_SPMI) || !XNU_HES_SPMI
int baldur_spmi_read8(uint32_t bus, uint32_t ppid, uint8_t reg, uint8_t *val_out);
int baldur_spmi_write8(uint32_t bus, uint32_t ppid, uint8_t reg, uint8_t val);
#endif /* !XNU_HES_SPMI */
int baldur_ufs_boot_update(const void *data, size_t length);
int baldur_power_source_state(void);
uint32_t baldur_thermal_settings(void);
int32_t baldur_cpu_temp_dc(void);
uint32_t baldur_cpu_thermal_tier(void);
bool baldur_cpu_vote_snapshot(uint64_t at, uint64_t vote_us[2], uint64_t vote_mhz_us[2], uint64_t below_us[2]);
bool baldur_cpu_tsens_snapshot(uint64_t at, int32_t hot[2], int32_t channel[2], uint32_t valid[2], int32_t *dc, uint32_t *tier);
uint64_t baldur_cpu_freq_snapshot(uint64_t *at, uint64_t *reads, uint64_t read_us[2], uint64_t mhz_us[2], uint64_t top_us[2]);
uint64_t baldur_dp_latches(uint64_t *underruns);
int baldur_dpu_ext_smmu_set(int mode);
int baldur_dpu_ext_smmu_get(void);
size_t baldur_dpu_ext_smmu_format(char *buf, size_t cap);
#if !defined(XNU_HES_DPU_DISPLAY) || !XNU_HES_DPU_DISPLAY
int baldur_dpu_layers_enable_set(int enable);
size_t baldur_dpu_format_timing(char *buf, size_t cap);
size_t baldur_dpu_format_standby_audit(char *buf, size_t cap);
int baldur_dpu_standby_mode_get(void);
int baldur_dpu_standby_mode_set(int mode);
size_t baldur_dpu_format_dfps_status(char *buf, size_t cap);
uint32_t baldur_dpu_refresh_get(void);
int baldur_dpu_refresh_set(uint32_t target_hz);
#endif /* !XNU_HES_DPU_DISPLAY */
size_t baldur_touch_format_status(char *buf, size_t cap);
int baldur_touch_get_sense_mode(void);
int baldur_touch_set_sense_mode(int mode);
int baldur_power_mode_get(void);
int baldur_ifpc_mark(uint32_t mark);
int baldur_rpmh_gmu_read(uint32_t *cx, uint32_t *mx);
size_t baldur_cam_run_phase0_census(char *dst, size_t cap);
size_t baldur_cam_format_status(char *dst, size_t cap);
int baldur_cam_trigger_probe(int mode);
size_t baldur_video_format_status(char *dst, size_t cap);
int baldur_video_trigger_probe(int mode);

void baldur_cpufreq_vm(bool active) { (void)active; }
#if !defined(XNU_HES_SPMI) || !XNU_HES_SPMI
int baldur_spmi_read8(uint32_t bus, uint32_t ppid, uint8_t reg, uint8_t *val_out)
{
	(void)bus; (void)ppid; (void)reg; (void)val_out;
	return -19;
}
int baldur_spmi_write8(uint32_t bus, uint32_t ppid, uint8_t reg, uint8_t val)
{
	(void)bus; (void)ppid; (void)reg; (void)val;
	return -19;
}
#endif /* !XNU_HES_SPMI */
int baldur_ufs_boot_update(const void *data, size_t length)
{
	(void)data; (void)length;
	return (int)0xe00002c7U; /* kIOReturnUnsupported */
}
uint32_t baldur_thermal_settings(void) { return 0U; }
#if !defined(XNU_HES_POWER) || !XNU_HES_POWER
int baldur_power_source_state(void) { return 0; }
int32_t baldur_cpu_temp_dc(void) { return -1000; }
uint32_t baldur_cpu_thermal_tier(void) { return 0U; }
int baldur_power_mode_get(void) { return 0; }
#endif
bool baldur_cpu_vote_snapshot(uint64_t at, uint64_t vote_us[2], uint64_t vote_mhz_us[2], uint64_t below_us[2])
{
	(void)at; (void)vote_us; (void)vote_mhz_us; (void)below_us;
	return false;
}
bool baldur_cpu_tsens_snapshot(uint64_t at, int32_t hot[2], int32_t channel[2], uint32_t valid[2], int32_t *dc, uint32_t *tier)
{
	(void)at; (void)hot; (void)channel; (void)valid; (void)dc; (void)tier;
	return false;
}
uint64_t baldur_cpu_freq_snapshot(uint64_t *at, uint64_t *reads, uint64_t read_us[2], uint64_t mhz_us[2], uint64_t top_us[2])
{
	(void)at; (void)reads; (void)read_us; (void)mhz_us; (void)top_us;
	return 0ULL;
}
uint64_t baldur_dp_latches(uint64_t *underruns)
{
	if (underruns) {
		*underruns = 0ULL;
	}
	return 0ULL;
}
int baldur_dpu_ext_smmu_set(int mode) { (void)mode; return -1; }
int baldur_dpu_ext_smmu_get(void) { return 0; }
size_t baldur_dpu_ext_smmu_format(char *buf, size_t cap)
{
	if (buf && cap) { buf[0] = '\0'; }
	return 0;
}
#if !defined(XNU_HES_DPU_DISPLAY) || !XNU_HES_DPU_DISPLAY
int baldur_dpu_layers_enable_set(int enable) { (void)enable; return -1; }
size_t baldur_dpu_format_timing(char *buf, size_t cap)
{
	if (buf && cap) { buf[0] = '\0'; }
	return 0;
}
size_t baldur_dpu_format_standby_audit(char *buf, size_t cap)
{
	if (buf && cap) { buf[0] = '\0'; }
	return 0;
}
int baldur_dpu_standby_mode_get(void) { return 0; }
int baldur_dpu_standby_mode_set(int mode) { (void)mode; return -1; }
size_t baldur_dpu_format_dfps_status(char *buf, size_t cap)
{
	if (buf && cap) { buf[0] = '\0'; }
	return 0;
}
uint32_t baldur_dpu_refresh_get(void) { return 0U; }
int baldur_dpu_refresh_set(uint32_t target_hz) { (void)target_hz; return -1; }
#endif /* !XNU_HES_DPU_DISPLAY */
#if !defined(XNU_HES_TOUCH) || !XNU_HES_TOUCH
size_t baldur_touch_format_status(char *buf, size_t cap)
{
	if (buf && cap) { buf[0] = '\0'; }
	return 0;
}
int baldur_touch_get_sense_mode(void) { return 0; }
int baldur_touch_set_sense_mode(int mode) { (void)mode; return -1; }
#endif /* !XNU_HES_TOUCH */
int baldur_ifpc_mark(uint32_t mark) { (void)mark; return 0; }
int baldur_rpmh_gmu_read(uint32_t *cx, uint32_t *mx)
{
	(void)cx; (void)mx;
	return -1;
}
#if !defined(XNU_HES_CAMERA) || !XNU_HES_CAMERA
size_t baldur_cam_run_phase0_census(char *dst, size_t cap)
{
	if (dst && cap) { dst[0] = '\0'; }
	return 0;
}
size_t baldur_cam_format_status(char *dst, size_t cap)
{
	if (dst && cap) { dst[0] = '\0'; }
	return 0;
}
int baldur_cam_trigger_probe(int mode) { (void)mode; return -1; }
#endif
size_t baldur_video_format_status(char *dst, size_t cap)
{
	if (dst && cap) { dst[0] = '\0'; }
	return 0;
}
int baldur_video_trigger_probe(int mode) { (void)mode; return -1; }
