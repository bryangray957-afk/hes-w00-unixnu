#pragma once
#include "volatile_data.h"

static const uint8_t hesRamZero[4096] = {};

// These private entry points own one complete wired VM page per allocation.
// On ARM64 the bytes are accessible through the existing physical map.
extern "C" uint8_t *hes_ram_page_take(void);
extern "C" void hes_ram_page_give(uint8_t *);

#ifndef HES_RAM_VM_BYTES
extern "C" uintptr_t hesRamVmBytes __asm__("_page_size");
#define HES_RAM_VM_BYTES hesRamVmBytes
#endif

// NativeRamBlock serializes requests with its gate. The sparse index is
// the only owner after import. Discard never moves another LBA's bytes.
class HesRamPages {
    unsigned peakBand = 0;
    unsigned reclaimedBand = 0;

    // Only free 4 KiB slots hold links. Hash siblings together so discard
    // can return the entire wired VM page without moving live disk data.
    struct Slot { Slot *next; };
    Slot *buckets[512] = {};
    unsigned cursor = 0, available = 0;

    static uintptr_t base(uint8_t *p) {
        return reinterpret_cast<uintptr_t>(p) & ~uintptr_t(16383);
    }

    void release(uint8_t *p) {
        if (HES_RAM_VM_BYTES == 4096) return hes_ram_page_give(p);
        const uintptr_t address = base(p);
        cursor = (address >> 14) % 512;
        Slot **links[3];
        unsigned found = 0;
        auto **head = &buckets[cursor];
        for (auto **link = head; *link; link = &(*link)->next) {
            if (base(reinterpret_cast<uint8_t *>(*link)) == address) {
                links[found++] = link;
                if (found == 3) {
                    // Unlink in reverse order while predecessors are valid.
                    while (found) {
                        auto **at = links[--found];
                        *at = (*at)->next;
                    }
                    available -= 3;
                    return hes_ram_page_give(reinterpret_cast<uint8_t *>(address));
                }
            }
        }
        auto *slot = reinterpret_cast<Slot *>(p);
        slot->next = *head;
        *head = slot;
        ++available;
    }

    void drop(RamSparseDisk &disk, uint32_t index, uint8_t **reuse = nullptr) {
        auto *page = disk.pages[index];
        disk.pages[index] = nullptr;
        disk.resident -= 4096;
        if (reuse && !*reuse) *reuse = page;
        else release(page);
    }

public:
    bool enabled = false;
    unsigned trims = 0, zeros = 0;

    // The seed importer always replaces a complete page. The regular write
    // path also initializes every byte on short and partial transfers.
    uint8_t *allocate() {
        if (available) {
            while (!buckets[cursor]) cursor = (cursor + 1) % 512;
            auto *slot = buckets[cursor];
            buckets[cursor] = slot->next;
            --available;
            return reinterpret_cast<uint8_t *>(slot);
        }
        auto *p = hes_ram_page_take();
        if (p && HES_RAM_VM_BYTES == 16384) {
            for (unsigned i = 1; i < 4; ++i) release(p + i * 4096);
        }
        return p;
    }

    void clear(SeedDisk &seed, RamSparseDisk &disk) {
        if (!enabled) return;
        // Either the import is incomplete, or hesVolatileData transferred
        // ownership to disk and cleared seed. The caller frees both indexes.
        for (uint64_t k = 0; k < seed.count; ++k) {
            release(seed.page[k]);
            seed.page[k] = nullptr;
        }
        seed.count = seed.resident = 0;
        if (disk.pages)
            for (uint64_t i = 0; i < disk.bytes / 4096; ++i)
                if (disk.pages[i]) drop(disk, static_cast<uint32_t>(i));
    }

    template<class Ops>
    uint64_t write(RamSparseDisk &disk, uint64_t offset, uint64_t length, Ops &ops, bool &oom) {
        oom = false;
        if (!disk.pages || offset > disk.bytes || length > disk.bytes - offset) return 0;
        uint8_t *spare = nullptr; // reuse a discarded zero page within this request
        uint64_t done = 0;
        while (done < length) {
            const uint64_t at = offset + done;
            const uint32_t i = at / 4096, skip = at & 4095;
            const uint64_t n = length - done < 4096 - skip ? length - done : 4096 - skip;
            const bool fresh = !disk.pages[i];
            uint8_t *page = fresh ? (spare ? spare : allocate()) : disk.pages[i];
            if (fresh) spare = nullptr;
            if (!page) { oom = true; break; }
            if (fresh && n != 4096) memset(page, 0, 4096);
            const uint64_t got = ops.read(done, page + skip, n);
            if (!got || got > n) {
                if (fresh) release(page);
                break;
            }
            if (fresh) {
                if (n == 4096 && got < n) memset(page + got, 0, n - got);
                disk.pages[i] = page;
                disk.resident += 4096;
            }
            if (!page[skip] && !memcmp(page, hesRamZero, 4096)) {
                drop(disk, i, &spare);
                ++zeros;
            }
            done += got;
            if (got != n) break;
        }
        if (spare) release(spare);
        return done;
    }

    template<class Extent>
    bool unmap(RamSparseDisk &disk, const Extent *ranges, uint32_t count) {
        if (!disk.pages || (count && !ranges)) return false;
        const uint64_t limit = disk.bytes / 512;
        for (uint32_t k = 0; k < count; ++k) {
            if (ranges[k].blockStart > limit ||
                ranges[k].blockCount > limit - ranges[k].blockStart) return false;
        }
        for (uint32_t k = 0; k < count; ++k) {
            const uint64_t end = ranges[k].blockStart + ranges[k].blockCount;
            for (uint64_t b = ranges[k].blockStart; b < end;) {
                uint32_t i = b / 8, sector = b & 7;
                uint64_t n = end - b < 8 - sector ? end - b : 8 - sector;
                if (disk.pages[i]) {
                    if (n != 8) memset(disk.pages[i] + sector * 512, 0, n * 512);
                    if (n == 8 || !memcmp(disk.pages[i], hesRamZero, 4096)) {
                        drop(disk, i);
                        ++trims;
                    }
                }
                b += n;
            }
        }
        return true;
    }

    // Emit at most once per new 64 MiB band for growth or reclamation.
    bool sample(uint64_t bytes) {
        unsigned band = static_cast<unsigned>(bytes >> 26);
        unsigned freed = (trims + zeros) >> 14;
        if (band <= peakBand && freed <= reclaimedBand) return false;
        if (band > peakBand) peakBand = band;
        reclaimedBand = freed;
        return true;
    }
};
