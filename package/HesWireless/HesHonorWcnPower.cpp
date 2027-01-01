// SPDX-License-Identifier: BSD-2-Clause-Patent
// Copyright (c) 2026, UniXNU contributors. All rights reserved.
// Adapter for the pinned Honor WCN sequence; see third_party/honor-win-pad/LICENSE.
#include <IOKit/IODeviceMemory.h>
#include <IOKit/IOLib.h>
#include <IOKit/IOLocks.h>
#include <string.h>
#include "HesHonorWcnPower.h"
#include "../HesTouch/HesAppsRscProto.h"
#include "../HesUsbHost/HesHonorMmio.h"

extern "C" {
int hes_spmi_channel_info(uint32_t, uint32_t, uint32_t *, uint32_t *) __attribute__((weak_import));
int baldur_spmi_read8(uint32_t, uint32_t, uint8_t, uint8_t *) __attribute__((weak_import));
int baldur_spmi_write8(uint32_t, uint32_t, uint8_t, uint8_t) __attribute__((weak_import));
}

namespace {
constexpr uint64_t kCmdDb = UINT64_C(0x81c60000);
constexpr uint32_t kCmdDbBytes = 0x20000;
IOLock *gLock;
bool gSharedUp, gPhyUp, gBtUp, gQuarantined;
IOLock *lockGet()
{
    auto *lock = __atomic_load_n(&gLock, __ATOMIC_ACQUIRE);
    if (lock) return lock;
    auto *candidate = IOLockAlloc();
    if (!candidate) return nullptr;
    if (__atomic_compare_exchange_n(&gLock, &lock, candidate, false,
                                    __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) return candidate;
    IOLockFree(candidate);
    return lock;
}

int voteSupplies(hes_honor_wcn_supplies kind)
{
    auto *copy = static_cast<uint8_t *>(IOMalloc(kCmdDbBytes));
    if (!copy) return -12;
    auto *memory = IODeviceMemory::withRange(kCmdDb, kCmdDbBytes);
    auto *mapping = memory ? memory->map(kIOMapAnywhere | kIOMapInhibitCache | kIOMapReadOnly) : nullptr;
    OSSafeReleaseNULL(memory);
    if (!mapping || mapping->getLength() < kCmdDbBytes || !mapping->getVirtualAddress()) {
        OSSafeReleaseNULL(mapping);
        IOFree(copy, kCmdDbBytes);
        return -12;
    }
    const heshonor::Page<false> data(
        reinterpret_cast<volatile uint32_t *>(mapping->getVirtualAddress()), kCmdDbBytes / 4);
    for (uint32_t i = 0; i < kCmdDbBytes / 4; ++i) {
        const uint32_t value = data[i];
        memcpy(copy + 4 * i, &value, 4);
    }
    mapping->release();
    struct hes_honor_wcn_power_plan plan = {};
    const bool valid = hes_honor_wcn_power_plan(copy, kCmdDbBytes, kind, &plan);
    IOFree(copy, kCmdDbBytes);
    if (!valid) return -13;
    for (unsigned i = 0; i < plan.count; ++i) {
        const auto &vote = plan.votes[i];
        // Preserve the pinned sequencer's acknowledged mode -> voltage ->
        // enable ordering; a multi-command TCS must not pipeline these writes.
        for (unsigned j = 0; j < vote.count; ++j)
            if (hes_apps_rsc_vote(vote.addresses + j, vote.values + j, 1) != HES_APPS_RSC_OK) {
                gQuarantined = true;
                return -5;
            }
        if (vote.wait_ms) IOSleep(vote.wait_ms);
    }
    return 0;
}

int channel(void *, uint32_t *owner)
{
    uint32_t apid;
    return hes_spmi_channel_info ? hes_spmi_channel_info(1, 0x98c, &apid, owner) : -6;
}
int read(void *, uint8_t reg, uint8_t *value)
{ return baldur_spmi_read8 ? baldur_spmi_read8(1, 0x98c, reg, value) : -6; }
int write(void *, uint8_t reg, uint8_t value)
{ return baldur_spmi_write8 ? baldur_spmi_write8(1, 0x98c, reg, value) : -6; }
int reset(bool high)
{
    const hes_honor_bt_reset_io io = {nullptr, channel, read, write};
    const int rc = hes_honor_wcn_bt_set_reset(&io, high);
    if (rc) gQuarantined = true;
    else gBtUp = high;
    return rc;
}
}

extern "C" int hes_honor_wcn_bt_reset(bool high)
{
    auto *lock = lockGet();
    if (!lock) return -12;
    IOLockLock(lock);
    const int rc = gQuarantined || (high && !gSharedUp) ? -5 : reset(high);
    IOLockUnlock(lock);
    return rc;
}

extern "C" int hes_honor_pcie0_phy_power_get()
{
    auto *lock = lockGet();
    if (!lock) return -12;
    IOLockLock(lock);
    const int rc = gQuarantined ? -5 : gPhyUp ? 0 : voteSupplies(HES_HONOR_WCN_PCIE_PHY);
    if (!rc) gPhyUp = true;
    IOLockUnlock(lock);
    return rc;
}

extern "C" int hes_honor_wcn_power_get(unsigned radio)
{
    if (radio > 1) return -1;
    auto *lock = lockGet();
    if (!lock) return -12;
    IOLockLock(lock);
    int rc = gQuarantined ? -5 : gSharedUp ? 0 : voteSupplies(HES_HONOR_WCN_SHARED);
    if (!rc && !gSharedUp) { gSharedUp = true; IOSleep(20); }
    if (!rc && radio == 1 && !gBtUp) {
        rc = reset(false);
        if (!rc) { IOSleep(100); rc = reset(true); }
        if (!rc) IOSleep(100);
    }
    IOLockUnlock(lock);
    return rc;
}
