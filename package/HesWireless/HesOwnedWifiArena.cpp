// SPDX-License-Identifier: BSD-2-Clause-Patent
#include <IOKit/IOBufferMemoryDescriptor.h>
#include <IOKit/IOLib.h>
#include <IOKit/IOLocks.h>
#include "HesOwnedWifiArena.h"
#include "HesOwnedWifiPool.h"
#include "HesOwnedWifiTables.h"

namespace {
constexpr unsigned kMetadataBlocks = 16384;
constexpr uint32_t kArenaBytes = heswifi::kOwnedMaxBytes;
constexpr uint64_t kPhysicalMask = UINT64_C(0x000000fffffff000);

struct Arena {
    IOBufferMemoryDescriptor *data = nullptr, *tables = nullptr;
    IOLock *lock = nullptr;
    uint8_t *base = nullptr;
    heswifi::Pool pool;
    heswifi::OwnedTableMap map{};
} arena;
unsigned initBusy, ready;

void fence() {
#if defined(__aarch64__) || defined(__arm64__)
    __asm__ volatile("dsb osh" ::: "memory");
#else
    __atomic_thread_fence(__ATOMIC_SEQ_CST);
#endif
}
bool initialized() { return __atomic_load_n(&ready, __ATOMIC_ACQUIRE) != 0; }

struct Buffer {
    IOBufferMemoryDescriptor *memory = nullptr;
    uint8_t *base = nullptr;
    uint64_t physical = 0;
    bool prepared = false;
    bool allocate(size_t bytes) {
        const IOOptionBits flags = static_cast<IOOptionBits>(kIODirectionInOut) |
            static_cast<IOOptionBits>(kIOMemoryMapperNone) |
            static_cast<IOOptionBits>(kIOMemoryPhysicallyContiguous) |
            static_cast<IOOptionBits>(kIOMapWriteCombineCache);
        memory = IOBufferMemoryDescriptor::inTaskWithPhysicalMask(
            kernel_task, flags, bytes, kPhysicalMask);
        if (!memory || memory->prepare() != kIOReturnSuccess) return false;
        prepared = true;
        IOByteCount contiguous = 0;
        physical = memory->getPhysicalSegment(0, &contiguous, kIOMemoryMapperNone);
        base = static_cast<uint8_t *>(memory->getBytesNoCopy());
        return base && !(reinterpret_cast<uintptr_t>(base) & 4095) &&
            memory->getLength() >= bytes && contiguous >= bytes &&
            heswifi::ownedPhysicalSpan(physical, bytes);
    }
    void discard() {
        if (prepared) memory->complete();
        OSSafeReleaseNULL(memory);
    }
};
}

bool hes_wifi_owned_init() {
    if (initialized()) return true;
    if (__atomic_exchange_n(&initBusy, 1u, __ATOMIC_ACQ_REL)) return false;
    if (initialized()) {
        __atomic_store_n(&initBusy, 0u, __ATOMIC_RELEASE);
        return true;
    }
    IOLock *lock = IOLockAlloc();
    auto *blocks = static_cast<heswifi::Pool::Block *>(
        IOMalloc(kMetadataBlocks * sizeof(heswifi::Pool::Block)));
    Buffer data, tables;
    heswifi::Pool pool;
    heswifi::OwnedTableMap map{};
    const size_t tableBytes = heswifi::ownedTableBytes(kArenaBytes);
    const bool ok = lock && blocks && data.allocate(kArenaBytes) && tables.allocate(tableBytes) &&
        pool.init(blocks, kMetadataBlocks, kArenaBytes, heswifi::kOwnedIova) &&
        heswifi::buildOwnedTables(tables.base, tableBytes, tables.physical,
            data.physical, kArenaBytes, &map);
    if (ok) {
        bzero(data.base, kArenaBytes);
        fence();
        arena.data = data.memory; arena.tables = tables.memory;
        arena.lock = lock; arena.base = data.base; arena.pool = pool; arena.map = map;
        __atomic_store_n(&ready, 1u, __ATOMIC_RELEASE);
    } else {
        tables.discard(); data.discard();
        if (blocks) IOFree(blocks, kMetadataBlocks * sizeof(heswifi::Pool::Block));
        if (lock) IOLockFree(lock);
    }
    __atomic_store_n(&initBusy, 0u, __ATOMIC_RELEASE);
    return ok;
}

bool hes_wifi_owned_view(HesOwnedWifiView *out) {
    if (!out || !initialized()) return false;
    IOLockLock(arena.lock);
    const HesOwnedWifiView view{arena.base, arena.map.physical, arena.map.iova, arena.map.ttbr0,
        arena.map.bytes, arena.map.tableBytes, arena.pool.used, arena.pool.peak};
    IOLockUnlock(arena.lock);
    *out = view;
    return true;
}

void *hes_wifi_owned_alloc(size_t bytes, uint64_t *iova) {
    if (!iova || !initialized()) return nullptr;
    IOLockLock(arena.lock);
    const uint32_t offset = arena.pool.allocate(bytes);
    IOLockUnlock(arena.lock);
    if (!offset) return nullptr;
    void *p = arena.base + offset;
    bzero(p, (bytes + 4095) & ~size_t(4095));
    fence();
    *iova = arena.map.iova + offset;
    return p;
}

void hes_wifi_owned_free(void *p) {
    if (!initialized()) return;
    const uintptr_t address = reinterpret_cast<uintptr_t>(p);
    const uintptr_t base = reinterpret_cast<uintptr_t>(arena.base);
    if (address < base || address - base >= arena.map.bytes) return;
    IOLockLock(arena.lock);
    (void)arena.pool.release(uint32_t(address - base));
    IOLockUnlock(arena.lock);
}

uint64_t hes_wifi_owned_map(void *p, size_t bytes) {
    if (!initialized()) return 0;
    const uintptr_t address = reinterpret_cast<uintptr_t>(p);
    const uintptr_t base = reinterpret_cast<uintptr_t>(arena.base);
    if (address < base || address - base >= arena.map.bytes) return 0;
    IOLockLock(arena.lock);
    const uint64_t iova = arena.pool.map(uint32_t(address - base), bytes);
    IOLockUnlock(arena.lock);
    return iova;
}

bool hes_wifi_owned_sync(uint64_t iova, size_t bytes) {
    if (!initialized() || iova < arena.map.iova || iova - arena.map.iova >= arena.map.bytes)
        return false;
    IOLockLock(arena.lock);
    const bool valid = arena.pool.map(uint32_t(iova - arena.map.iova), bytes) == iova;
    IOLockUnlock(arena.lock);
    if (valid) fence();
    return valid;
}
