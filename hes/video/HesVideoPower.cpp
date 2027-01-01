// SPDX-License-Identifier: BSD-2-Clause-Patent
// HES-W00 (SM8850P / Kaanapali) video RPMh + BCM power votes for the Iris VPU.
// Derived from UniXNU-iceland package/power/IcelandWcnPower.cpp; the shared
// APPS RSC DRV2 TCS0 mailbox is serialized by HesRsc with touch and WCN.
// Never zero mmcx.lvl/mxc.lvl/MM0/SH1/CN0 on release: MDSS scanout shares them.
#include <IOKit/IOLib.h>
#include <IOKit/IODeviceMemory.h>
#include <IOKit/IOMemoryDescriptor.h>
#include <IOKit/IOLocks.h>
#include <stdint.h>
#include <string.h>
#include "../daily/HesRsc.h"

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
uint32_t gVideoMask = 0;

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
        if (outFoundMask) *outFoundMask = gVideoMask;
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

    unsigned ackOk = 0, ackTo = 0, inherited = 0;
    auto raise = [&](unsigned bit, uint32_t addr, uint32_t val, HesRscKind kind) {
        if (ackTo) return;
        const auto rc = hes_rsc_raise(rscW.va,addr,val,kind);
        if (rc == HesRscResult::Satisfied) ++ackOk;
        else if (rc == HesRscResult::Inherited) inherited |= bit;
        else ++ackTo;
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

    // Never change shared resources if mandatory command-DB entries
    // are absent. Only MM1 is exclusive to the video client.
    if ((mask & 7u) == 7u) {
        raise(2,mxc.address,mxcLvl,HesRscKind::Level);
        raise(1,mmcx.address,mmcxLvl,HesRscKind::Level);
        if (mask & 16u) raise(16,cn0.address,1,HesRscKind::EnableMask);
        if (mask & 8u) raise(8,sh1.address,1,HesRscKind::EnableMask);
        if (mask & 32u) raise(32,mm0.address,(0x400u << 14) | 0x400u,HesRscKind::Bandwidth);
        if (!ackTo) {
            const unsigned val=0x60000001u;
            if (hes_rsc_vote(rscW.va,&mm1.address,&val,1)) ++ackOk;
            else ++ackTo;
        }
    }
    // No shared setting is acknowledged on the inherited path. The
    // independent VideoCC power-domain and clock checks remain mandatory.
    if (inherited) hes_video_log("[video-pwr] preserved inherited votes=0x%x\n",inherited);
    IOSleep(5);

    hes_video_log("[video-pwr] RPMh mask=0x%x mmcx=%x(%u) mxc=%x(%u) mm1=%x sh1=%x cn0=%x mm0=%x ack=(%u,%u)\n",
                      mask, mmcx.address, mmcxLvl, mxc.address, mxcLvl,
                      mm1.address, sh1.address, cn0.address, mm0.address, ackOk, ackTo);

    unmapWin(rscW);
    IOFree(db, kCmdDbSize);
    if (outFoundMask) *outFoundMask = mask;
    if ((mask & 7u) == 7u && ackTo == 0u) {
        gVideoMask = mask | (inherited << 16);
        if (outFoundMask) *outFoundMask = gVideoMask;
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



    // Release ONLY video-exclusive MM1 BCM (qnm_video_v_cpu/mvp).
    // CRITICAL: NEVER zero mmcx.lvl, mxc.lvl, MM0, SH1, or CN0 on APPS RSC DRV2!
    // Bootloader-initialized DPU/MDSS display scanout shares APPS DRV2's mmcx.lvl + MM0 + SH1;
    // zeroing them collapses the MDSS power domain and causes an immediate black screen!
    QcomRpmhResource mm1 = {};
    constexpr uint32_t kBcmZero = (1u << 30); // commit=1, valid=0, x=0, y=0
    const bool released = !qcom_cmd_db_find(db, kCmdDbSize, "MM1", &mm1) &&
        hes_rsc_vote(rscW.va, &mm1.address, &kBcmZero, 1);

    unmapWin(rscW);
    IOFree(db, kCmdDbSize);
    // A failed release has unknown completion. The next vote must
    // acquire an idle set and confirm the full request again.
    gVideoRailsUp = false;
    IOLockUnlock(l);
    return released ? 0 : -5;
}
