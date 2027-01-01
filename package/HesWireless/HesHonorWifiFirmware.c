/* SPDX-License-Identifier: BSD-2-Clause-Patent */
#include "HesHonorWifiFirmware.h"
#include <stddef.h>

bool hes_honor_wifi_selector(uint32_t soc_hw_version, bool read_ok, uint32_t *out)
{
    if (!read_ok || soc_hw_version == UINT32_MAX || !out) return false;
    *out = (soc_hw_version >> 8) & 15u;
    return true;
}

static bool fetch(hes_honor_wifi_cache_get get, const char *name,
                  struct hes_honor_wifi_blob *out)
{
    const uint8_t *data = NULL;
    uint32_t bytes = 0;
    /* Same maximum as the shared addon decompressor. Validation of the
     * firmware image format remains the boot engine's responsibility. */
    if (get(name, &data, &bytes) || !data || !bytes || bytes > (8u << 20))
        return false;
    *out = (struct hes_honor_wifi_blob){data, bytes};
    return true;
}

bool hes_honor_wifi_firmware_load(uint32_t selector, bool observed,
    hes_honor_wifi_cache_get get, struct hes_honor_wifi_firmware *out)
{
    if (!observed || selector > 15u || !get || !out) return false;
    struct hes_honor_wifi_firmware result = {0};
    result.selector = selector;
    if (!fetch(get, selector == 2 ? "amss20.bin" : "amss.bin", &result.amss) ||
        !fetch(get, selector == 2 ? "phy_ucode20.elf" : "phy_ucode.elf", &result.m3) ||
        !fetch(get, "hes_w00_bdwlan.elf", &result.board)) return false;
    *out = result;
    return true;
}
