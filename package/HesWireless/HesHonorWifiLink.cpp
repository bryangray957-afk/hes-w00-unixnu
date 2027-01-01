// SPDX-License-Identifier: BSD-2-Clause-Patent
#include <IOKit/IODeviceMemory.h>
#include <IOKit/IOLib.h>
#include <kern/thread.h>
#include <kern/sched_prim.h>
#include <pexpert/pexpert.h>
#include "HesHonorWifiLink.h"
#include "HesHonorWcnPower.h"
#include "HesHonorWifiFirmware.h"
#include "HesWcn7850Hw.h"
#include "../HesUsbHost/HesHonorMmio.h"
#include "../HesTouch/HesAppsGcc.h"

extern "C" int baldur_addon_fw_get_cached(const char *, const uint8_t **, uint32_t *);
extern "C" bool hes_display_first_flip_seen(void);
namespace {
struct Window {
    uint64_t physical; uint32_t bytes;
    IOMemoryMap *map = nullptr;
    heshonor::Page<true> words{};
};
// No enclosing TLMM base, SMMU, BT GPIO, fixed DMA backing or firmware DT map.
Window windows[] = {
    {HES_WCN_GCC_BASE + 0x52000, 0x1c},
    {HES_WCN_GCC_BASE + 0x6b000, 0x1030},
    {UINT64_C(0x01fd5044), 4},
    {HES_WCN_TLMM_BASE + 16 * 0x1000, 8},
    {HES_WCN_TLMM_BASE + 18 * 0x1000, 4},
    {HES_WCN_TLMM_BASE + 19 * 0x1000, 4},
    {HES_WCN_TLMM_BASE + 102 * 0x1000, 8},
    {HES_WCN_TLMM_BASE + 103 * 0x1000, 4},
    {HES_WCN_TLMM_BASE + 104 * 0x1000, 4},
    {HES_WCN_PARF_BASE, 0x1004},
    {HES_WCN_PHY_BASE, HES_WCN_PHY_SIZE},
    {HES_WCN_DM_CORE_BASE, 0x1000},
    {HES_WCN_IATU_BASE, 0x224},
    {HES_WCN_DM_CORE_BASE + 0x100000, 0x18},
    {HES_WCN_OBSERVED_EP_BASE + 0x224, 4},
};
unsigned started;
hes_honor_wifi_link_result result{};
hes_honor_wifi_firmware firmware{};

bool mapWindows()
{
    constexpr uint64_t mask = 0x3fff;
    for (auto &w : windows) {
        const uint64_t skew = w.physical & mask;
        const uint64_t span = (skew + w.bytes + mask) & ~mask;
        IODeviceMemory *memory = IODeviceMemory::withRange(w.physical & ~mask, span);
        w.map = memory ? memory->map(kIOMapAnywhere | kIOMapInhibitCache) : nullptr;
        OSSafeReleaseNULL(memory);
        if (!w.map || w.map->getLength() < span || !w.map->getVirtualAddress()) return false;
        w.words = heshonor::Page<true>(reinterpret_cast<volatile uint32_t *>(
            w.map->getVirtualAddress() + skew), w.bytes / 4);
    }
    return true;
}
void discardWindows()
{
    // Only before the first hardware write. After that all maps stay pinned.
    for (auto &w : windows) { w.words = {}; OSSafeReleaseNULL(w.map); }
}
Window *window(uint64_t pa)
{
    if (pa & 3) return nullptr;
    for (auto &w : windows)
        if (w.words && pa >= w.physical && pa - w.physical <= w.bytes - 4) return &w;
    return nullptr;
}
bool read(void *, uint64_t pa, uint32_t *value)
{
    auto *w = window(pa);
    if (!w || !value) return false;
    *value = w->words[(pa - w->physical) / 4];
    return true;
}
bool write(void *, uint64_t pa, uint32_t value)
{
    auto *w = window(pa);
    // Endpoint identity, class and SOC_HW_VERSION are always read-only.
    constexpr uint64_t cfg = HES_WCN_DM_CORE_BASE + 0x100000;
    if (!w || pa == HES_WCN_OBSERVED_EP_BASE + 0x224 ||
        (pa >= cfg && pa < cfg + 0x18 && pa != cfg + 4 &&
         pa != cfg + 0x10 && pa != cfg + 0x14)) return false;
    // The sequencer's read occurred outside the shared clock owner. Pass
    // only WLAN's requested bits; never replay its stale unowned bit values.
    if (pa == HES_WCN_GCC_BASE + 0x52000)
        return hes_apps_gcc_vote_or(0x52000, value & ((1u << 12) | (1u << 19) | (1u << 22)));
    if (pa == HES_WCN_GCC_BASE + 0x52008)
        return hes_apps_gcc_vote_or(0x52008, value & 0x7f);
    if (pa == HES_WCN_GCC_BASE + 0x52018)
        return hes_apps_gcc_vote_or(0x52018, value & (1u << 31));
    w->words[(pa - w->physical) / 4] = value;
    return true;
}
void delay(void *, unsigned us)
{
    if (us >= 1000) { IOSleep(us / 1000); us %= 1000; }
    if (us) IODelay(us);
}
int supplies(void *, unsigned which)
{
    return which ? hes_honor_pcie0_phy_power_get() : hes_honor_wcn_power_get(0);
}
void worker(void *, wait_result_t)
{
    for (unsigned i = 0; i < 200 && !hes_display_first_flip_seen(); ++i) IOSleep(50);
    if (!hes_display_first_flip_seen()) {
        printf("HES WIFI LINK: display not ready; no power/MMIO writes\n");
        thread_terminate(current_thread()); return;
    }
    const uint8_t *qmp = nullptr; uint32_t bytes = 0;
    if (baldur_addon_fw_get_cached("wifi-qmp.bin", &qmp, &bytes) ||
        !hes_honor_wifi_qmp_valid(qmp, bytes) || !mapWindows()) {
        discardWindows();
        printf("HES WIFI LINK: private QMP or mapping unavailable; no power/MMIO writes\n");
        thread_terminate(current_thread()); return;
    }
    const hes_honor_wifi_link_io io{nullptr, read, write, delay, supplies};
    const bool linked = hes_honor_wifi_link_run(&io, qmp, bytes, &result);
    const bool paired = linked && hes_honor_wifi_firmware_load(
        result.selector, true, baldur_addon_fw_get_cached, &firmware);
    printf("HES WIFI LINK: linked=%u phase=%u ep=%08x rev=%u bar=%u ms=%u pair=%u (DMA disabled)\n",
        linked ? 1u : 0u, result.phase, result.endpoint, result.selector,
        result.bar_bytes, result.link_ms, paired ? 1u : 0u);
    if (!paired && result.phase >= HES_WIFI_LINK_RESET) {
        // Bounded best-effort isolation of our two reset latches only. Keep
        // supplies/clocks/maps pinned; do not replay or restore uncertain state.
        (void)write(nullptr, HES_WCN_TLMM_BASE + 102 * 0x1000 + 4, 0);
        (void)write(nullptr, HES_WCN_TLMM_BASE + 16 * 0x1000 + 4, 0);
    }
    thread_terminate(current_thread());
}
}
extern "C" bool hes_honor_wifi_link_start(void)
{
    unsigned mode = 0, legacy = 0;
    if (!PE_parse_boot_argn("honorwifi", &mode, sizeof(mode))) return false;
    // The explicit branch always consumes startup, even for value 0/error.
    if (__atomic_exchange_n(&started, 1u, __ATOMIC_ACQ_REL)) return true;
    (void)PE_parse_boot_argn("hes-wifi", &legacy, sizeof(legacy));
    if (mode != 1 || legacy) {
        printf("HES WIFI LINK: requires honorwifi=1 and legacy Stage disabled\n"); return true;
    }
    thread_t thread = THREAD_NULL;
    if (kernel_thread_start(worker, nullptr, &thread) == KERN_SUCCESS) thread_deallocate(thread);
    else printf("HES WIFI LINK: worker creation failed; no retry\n");
    return true;
}
