/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#ifndef HES_HONOR_WIFI_FIRMWARE_H
#define HES_HONOR_WIFI_FIRMWARE_H
#include <stdbool.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

struct hes_honor_wifi_blob { const uint8_t *data; uint32_t bytes; };
struct hes_honor_wifi_firmware {
    struct hes_honor_wifi_blob amss, m3, board;
    uint32_t selector;
};
typedef int (*hes_honor_wifi_cache_get)(const char *, const uint8_t **, uint32_t *);

/* Original CNSS derives the selector from SOC_HW_VERSION (BAR0 + 0x224),
 * bits 11:8. Caller must have verified endpoint identity, powered link,
 * BAR forwarding and a successful bounded non-writeback register read.
 * An all-ones read is a failure. On failure out remains unchanged. */
bool hes_honor_wifi_selector(uint32_t soc_hw_version, bool read_ok, uint32_t *out);

/* The hardware owner must obtain the CNSS-equivalent revision selector and
 * keep it unchanged for the radio session. An unobserved/default/failed
 * read is not evidence. This loader reads only original-name addon cache
 * entries, returns one complete revision-matched bundle, and never falls
 * back to a different pair or to the legacy renamed m3.bin slot. Packaging
 * must preserve original stock bytes under the selected original names.
 * Cache storage must remain pinned for the complete radio lifetime.
 * On failure out remains unchanged. No device access occurs here. */
bool hes_honor_wifi_firmware_load(uint32_t selector, bool observed,
    hes_honor_wifi_cache_get get, struct hes_honor_wifi_firmware *out);
#ifdef __cplusplus
}
#endif
#endif
