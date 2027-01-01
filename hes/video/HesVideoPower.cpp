// SPDX-License-Identifier: BSD-2-Clause-Patent
// HES-W00 (SM8850P / Kaanapali) video RPMh + BCM power votes for the Iris VPU.
// Derived from UniXNU-iceland package/power/IcelandWcnPower.cpp; the shared
// APPS RSC DRV2 TCS0 mailbox is serialized by this module's own lock.
// Never zero mmcx.lvl/mxc.lvl/MM0/SH1/CN0 on release: MDSS scanout shares them.
#include <IOKit/IOLib.h>
#include <IOKit/IODeviceMemory.h>
#include <IOKit/IOMemoryDescriptor.h>
#include <IOKit/IOLocks.h>
#include <stdint.h>
#include <string.h>

extern "C" {
#include "QcomRpmh.h"
void hes_video_log(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
int hes_video_rpmh_vote(uint32_t *outFoundMask);
int hes_video_rpmh_unvote(void);
}

namespace {
constexpr uint64_t kCmdDbBase = 0x81c60000ULL;
constexpr uint64_t kCmdDbSize = 0x00020000ULL;
constexpr uint64_t kRscDrv    = 0x18920000ULL;
constexpr uint32_t kRscTcs    = 0x0d00u;

struct Win { IOMemoryMap *map = nullptr; volatile uint32_t *va = nullptr; };

bool mapWin(Win &w, uint64_t base, uint64_t size) {
    IODeviceMemory *m = IODeviceMemory::withRange(base, size);
    w.map = m ? m->map(kIOMapAnywhere | kIOMapInhibitCache) : nullptr;
    if (m) m->release();
    w.va = w.map ? reinterpret_cast<volatile uint32_t *>(w.map->getVirtualAddress()) : nullptr;
    return w.va != nullptr;
}
void unmapWin(Win &w) {
    if (w.map) w.map->release();
    w.map = nullptr;
    w.va = nullptr;
}

IOLock *gLock = nullptr;
bool gVideoRailsUp = false;

IOLock *getLock() {
    IOLock *l = __atomic_load_n(&gLock, __ATOMIC_ACQUIRE);
    if (l) return l;
    IOLock *cand = IOLockAlloc();
    if (!cand) return nullptr;
    if (!__atomic_compare_exchange_n(&gLock, &l, cand, false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) {
        IOLockFree(cand);
        return l;
    }
    return cand;
}
}  // namespace

extern "C" int hes_video_rpmh_vote(uint32_t *outFoundMask) {
    IOLock *l = getLock();
    if (!l) return -12;
    IOLockLock(l);
    if (gVideoRailsUp) {
        if (outFoundMask) *outFoundMask = 7u;
        IOLockUnlock(l);
        return 0;
    }

    uint8_t *db = static_cast<uint8_t *>(IOMalloc(kCmdDbSize));
    if (!db) {
        IOLockUnlock(l);
        return -12;
    }
    Win dbW, rscW;
    if (!mapWin(dbW, kCmdDbBase, kCmdDbSize)) {
        IOFree(db, kCmdDbSize);
        IOLockUnlock(l);
        return -12;
    }
    for (uint64_t i = 0; i < kCmdDbSize; i += 4) {
        uint32_t w = dbW.va[i / 4];
        memcpy(db + i, &w, 4);
    }
    unmapWin(dbW);

    if (!mapWin(rscW, kRscDrv, 0x10000)) {
        IOFree(db, kCmdDbSize);
        IOLockUnlock(l);
        return -12;
    }

    const uint32_t drvId = rscW.va[0];
    const QcomRscLayout layout = qcom_rsc_layout(drvId);
    const unsigned tcs = 0;
    const uint32_t tcsBit = 1u << tcs;
    rscW.va[kRscTcs / 4] |= tcsBit;
    __asm__ volatile("dsb sy" ::: "memory");

    unsigned ackOk = 0, ackTo = 0;
    auto sendActive = [&](uint32_t addr, uint32_t val) {
        QcomRpmhWrite writes[16];
        unsigned n = qcom_rpmh_active_request(&layout, tcs, &addr, &val, 1, writes, 16);
        for (unsigned i = 0; i < n; ++i) rscW.va[(kRscTcs + writes[i].offset) / 4] = writes[i].value;
        __asm__ volatile("dsb sy" ::: "memory");
        bool acked = false;
        for (unsigned u = 0; u < 200u; ++u) {
            if (rscW.va[(kRscTcs + layout.irq_status) / 4] & tcsBit) { acked = true; break; }
            IODelay(50);
        }
        if (acked) ackOk++; else ackTo++;
        unsigned m = qcom_rpmh_finish(&layout, tcs, writes, 16);
        for (unsigned i = 0; i < m; ++i) rscW.va[(kRscTcs + writes[i].offset) / 4] = writes[i].value;
        __asm__ volatile("dsb sy" ::: "memory");
    };

    constexpr uint32_t kLevelNominal = 256u;
    QcomRpmhResource mmcx = {}, mxc = {}, mm1 = {}, sh1 = {}, cn0 = {}, mm0 = {};
    uint32_t mmcxLvl = 0, mxcLvl = 0, mask = 0;
    if (!qcom_cmd_db_find(db, kCmdDbSize, "mmcx.lvl", &mmcx) &&
        !qcom_rpmh_level_index(&mmcx, kLevelNominal, &mmcxLvl)) {
        mask |= 1u;
    }
    if (!qcom_cmd_db_find(db, kCmdDbSize, "mxc.lvl", &mxc) &&
        !qcom_rpmh_level_index(&mxc, kLevelNominal, &mxcLvl)) {
        mask |= 2u;
    }
    if (!qcom_cmd_db_find(db, kCmdDbSize, "MM1", &mm1)) mask |= 4u;
    if (!qcom_cmd_db_find(db, kCmdDbSize, "SH1", &sh1)) mask |= 8u;
    if (!qcom_cmd_db_find(db, kCmdDbSize, "CN0", &cn0)) mask |= 16u;
    if (!qcom_cmd_db_find(db, kCmdDbSize, "MM0", &mm0)) mask |= 32u;

    if (mask & 2u)  sendActive(mxc.address, mxcLvl);
    if (mask & 1u)  sendActive(mmcx.address, mmcxLvl);
    // Kaanapali video ICC path: qnm_video_v_cpu/mvp (MM1) -> qns_mem_noc_sf -> qnm_mnoc_sf (SH1) -> LLCC/DDR, plus CN0 (venus_cfg) & MM0.
    if (mask & 16u) sendActive(cn0.address, (1u << 30) | (1u << 29) | 1u);
    if (mask & 8u)  sendActive(sh1.address, (1u << 30) | (1u << 29) | 1u);
    if (mask & 4u)  sendActive(mm1.address, (1u << 30) | (1u << 29) | 1u);
    if (mask & 32u) sendActive(mm0.address, (1u << 30) | (1u << 29) | (0x400u << 14) | 0x400u);
    IOSleep(5);

    hes_video_log("[video-pwr] RPMh mask=0x%x mmcx=%x(%u) mxc=%x(%u) mm1=%x sh1=%x cn0=%x mm0=%x ack=(%u,%u)\n",
                      mask, mmcx.address, mmcxLvl, mxc.address, mxcLvl,
                      mm1.address, sh1.address, cn0.address, mm0.address, ackOk, ackTo);

    unmapWin(rscW);
    IOFree(db, kCmdDbSize);
    if (outFoundMask) *outFoundMask = mask;
    if ((mask & 7u) == 7u && ackTo == 0u) {
        gVideoRailsUp = true;
        IOLockUnlock(l);
        return 0;
    }
    IOLockUnlock(l);
    return -5;
}

extern "C" int hes_video_rpmh_unvote(void) {
    IOLock *l = getLock();
    if (!l) return -12;
    IOLockLock(l);
    if (!gVideoRailsUp) {
        IOLockUnlock(l);
        return 0;
    }

    uint8_t *db = static_cast<uint8_t *>(IOMalloc(kCmdDbSize));
    if (!db) {
        IOLockUnlock(l);
        return -12;
    }
    Win dbW, rscW;
    if (!mapWin(dbW, kCmdDbBase, kCmdDbSize)) {
        IOFree(db, kCmdDbSize);
        IOLockUnlock(l);
        return -12;
    }
    for (uint64_t i = 0; i < kCmdDbSize; i += 4) {
        uint32_t w = dbW.va[i / 4];
        memcpy(db + i, &w, 4);
    }
    unmapWin(dbW);

    if (!mapWin(rscW, kRscDrv, 0x10000)) {
        IOFree(db, kCmdDbSize);
        IOLockUnlock(l);
        return -12;
    }

    const uint32_t drvId = rscW.va[0];
    const QcomRscLayout layout = qcom_rsc_layout(drvId);
    const unsigned tcs = 0;
    const uint32_t tcsBit = 1u << tcs;
    rscW.va[kRscTcs / 4] |= tcsBit;
    __asm__ volatile("dsb sy" ::: "memory");

    unsigned ackOk = 0, ackTo = 0;
    auto sendActive = [&](uint32_t addr, uint32_t val) {
        QcomRpmhWrite writes[16];
        unsigned n = qcom_rpmh_active_request(&layout, tcs, &addr, &val, 1, writes, 16);
        for (unsigned i = 0; i < n; ++i) rscW.va[(kRscTcs + writes[i].offset) / 4] = writes[i].value;
        __asm__ volatile("dsb sy" ::: "memory");
        bool acked = false;
        for (unsigned u = 0; u < 200u; ++u) {
            if (rscW.va[(kRscTcs + layout.irq_status) / 4] & tcsBit) { acked = true; break; }
            IODelay(50);
        }
        if (acked) ackOk++; else ackTo++;
        unsigned m = qcom_rpmh_finish(&layout, tcs, writes, 16);
        for (unsigned i = 0; i < m; ++i) rscW.va[(kRscTcs + writes[i].offset) / 4] = writes[i].value;
        __asm__ volatile("dsb sy" ::: "memory");
    };

    // Release ONLY video-exclusive MM1 BCM (qnm_video_v_cpu/mvp).
    // CRITICAL: NEVER zero mmcx.lvl, mxc.lvl, MM0, SH1, or CN0 on APPS RSC DRV2!
    // Bootloader-initialized DPU/MDSS display scanout shares APPS DRV2's mmcx.lvl + MM0 + SH1;
    // zeroing them collapses the MDSS power domain and causes an immediate black screen!
    QcomRpmhResource mm1 = {};
    constexpr uint32_t kBcmZero = (1u << 30); // commit=1, valid=0, x=0, y=0
    if (!qcom_cmd_db_find(db, kCmdDbSize, "MM1", &mm1)) sendActive(mm1.address, kBcmZero);

    unmapWin(rscW);
    IOFree(db, kCmdDbSize);
    gVideoRailsUp = false;
    IOLockUnlock(l);
    return (ackTo == 0u) ? 0 : -5;
}
