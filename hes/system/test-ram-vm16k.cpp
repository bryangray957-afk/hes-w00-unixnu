// Exercise the actual Data allocator with aligned, independently owned VM pages.
#include "test-data-buffer.h"
#include <algorithm>
#include <random>
#include <unordered_set>
#define HES_RAM_VM_BYTES 16384
#include "ram_pages.h"

static std::unordered_set<void *> wired;
static bool exhausted;
extern "C" uint8_t *hes_ram_page_take() {
    if (exhausted) return nullptr;
    void *p = nullptr;
    int rc = posix_memalign(&p, 16384, 16384);
    assert(rc == 0 && wired.insert(p).second);
    memset(p, 0xa5, 16384); // Wired pages are not guaranteed to be zero.
    return static_cast<uint8_t *>(p);
}
extern "C" void hes_ram_page_give(uint8_t *p) {
    assert(wired.erase(p) == 1);
    free(p);
}
int main() {
    HesRamPages pool;
    pool.enabled = true;
    RamSparseDisk disk{};
    constexpr unsigned count = 32768;
    std::vector<uint8_t *> slots(count);
    std::vector<unsigned> order(count);
    disk.pages = slots.data();
    disk.bytes = count * 4096ull;
    std::mt19937 rng(156);
    struct Extent { uint64_t blockStart, blockCount; };
    for (unsigned round = 0; round < 3; ++round) {
        for (unsigned i = 0; i < count; ++i) {
            order[i] = i;
            if (!slots[i]) {
                slots[i] = pool.allocate();
                assert(slots[i]);
                disk.resident += 4096;
                memcpy(slots[i], &i, sizeof(i));
            }
        }
        assert(wired.size() == count / 4);
        exhausted = true;
        assert(!pool.allocate());
        exhausted = false;
        std::shuffle(order.begin(), order.end(), rng);
        for (unsigned j = 0; j < (round == 2 ? count : count / 2); ++j) {
            unsigned i = order[j];
            assert(!memcmp(slots[i], &i, sizeof(i)));
            Extent e{8ull * i, 8};
            assert(pool.unmap(disk, &e, 1) && !slots[i]);
        }
    }
    assert(wired.empty() && !disk.resident);
    // Fill four siblings. An exhausted write across the VM page boundary
    // can update the end of the first page but must leave the next one absent.
    Ops io;
    bool oom = false;
    memset(io.buf, 0x31, sizeof(io.buf));
    for (unsigned i=0; i<4; ++i)
        assert(pool.write(disk, i*4096, 4096, io, oom)==4096 && !oom);
    assert(wired.size()==1 && disk.resident==16384);
    exhausted=true;
    memset(io.buf, 0x72, sizeof(io.buf));
    assert(pool.write(disk, 16384-511, 1024, io, oom)==511 && oom);
    assert(!slots[4] && disk.resident==16384 && !memcmp(slots[3]+3585,io.buf,511));
    exhausted=false;
    assert(pool.write(disk, 16384, 513, io, oom)==513 && !oom);
    assert(wired.size()==2 && !memcmp(slots[4],io.buf,513));
    assert(!memcmp(slots[4]+513,hesRamZero,4096-513));
    Extent partial{31,2};
    assert(pool.unmap(disk,&partial,1));
    assert(!memcmp(slots[3]+3584,hesRamZero,512));
    assert(!memcmp(slots[4],hesRamZero,512) && slots[4][512]==0x72);
    for (unsigned i=0; i<3; ++i)
        for (unsigned j=0; j<4096; ++j) assert(slots[i][j]==0x31);
    Extent head{0,32};
    assert(pool.unmap(disk,&head,1) && wired.size()==1 && disk.resident==4096);
    assert(slots[4][512]==0x72);
    SeedDisk seed{};
    pool.clear(seed,disk);
    assert(wired.empty() && !disk.resident);
    puts("VM16K Data: 32768 slots, sibling isolation, split OOM, cross-page trim and full release OK");
}
