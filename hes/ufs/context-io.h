#pragma once
#include <stdint.h>
namespace hesufs {
// GR1 and a single provider-mapped context page. Do not map the complete
// SMMU register range or touch another client's context.
class ContextIO {
    volatile uint32_t *gr = nullptr, *cb = nullptr;
    unsigned bank = ~0u;
    static void fence() {
#if defined(__aarch64__)
        __asm__ volatile("dsb sy" ::: "memory");
#else
        __atomic_thread_fence(__ATOMIC_SEQ_CST);
#endif
    }
    bool validGr(unsigned off) const { return gr && (off == bank * 4 || off == 0x800 + bank * 4); }
    static bool config(unsigned off) {
        return off == 0 || off == 0x10 || off == 0x30 || off == 0x38 || off == 0x3c;
    }

  public:
    ContextIO() = default;
    ContextIO(const ContextIO &) = delete;
    bool bindPages(unsigned index, volatile uint32_t *attrs, volatile uint32_t *context) {
        if (cb || index >= 81 || !attrs || !context || attrs == context ||
            ((uintptr_t(attrs) | uintptr_t(context)) & 4095))
            return false;
        bank = index;
        gr = attrs;
        cb = context;
        return true;
    }
    uint32_t faultStatus() const {
        if (!cb)
            return UINT32_MAX;
        auto status = cb[0x58 / 4];
        fence();
        return status;
    }
    void clearFault(uint32_t status) {
        if (cb) {
            cb[0x58 / 4] = status & 0xc00001feu;
            fence();
        }
    }
    void terminateStall() {
        if (cb) {
            cb[0x08 / 4] = 1;
            fence();
        }
    }
    bool publishTables(uint64_t root) {
        if (!cb || !root || (root & 4095) || root >> 36)
            return false;
        fence();
        return true;
    }
    void writeGr1(unsigned off, uint32_t value) {
        if (validGr(off)) {
            gr[off / 4] = value;
            fence();
        }
    }
    uint32_t readGr1(unsigned off) {
        if (!validGr(off))
            return UINT32_MAX;
        auto v = gr[off / 4];
        fence();
        return v;
    }
    void contextWrite(unsigned off, uint32_t value) {
        if (cb && (config(off) || off == 0x610 || off == 0x7f0)) {
            cb[off / 4] = value;
            fence();
        }
    }
    // Batched context readback (control/TCR/MAIR/FSR and TTBR0/1): one
    // barrier completes the whole snapshot. Callers hold the domain lock and
    // keep the same per-field checks as the former per-register reads.
    void readContextState(uint32_t &control, uint32_t &fault,
                          uint32_t *tcr = nullptr, uint64_t *ttbr0 = nullptr) const {
        if (!cb) {
            control = fault = UINT32_MAX;
            if (tcr) *tcr = UINT32_MAX;
            if (ttbr0) *ttbr0 = UINT64_MAX;
            return;
        }
        fault = cb[0x58 / 4];
        control = cb[0];
        if (tcr) *tcr = cb[0x30 / 4];
        if (ttbr0) {
#if defined(__aarch64__)
            uint64_t v;
            __asm__ volatile("ldr %0, [%1]" : "=r"(v) : "r"(cb + 0x20 / 4) : "memory");
            *ttbr0 = v;
#else
            *ttbr0 = uint64_t(cb[0x20 / 4]) | (uint64_t(cb[0x20 / 4 + 1]) << 32);
#endif
        }
        fence();
    }
    void readGr1Pair(uint32_t &first, uint32_t &at800) const {
        if (!gr) {
            first = at800 = UINT32_MAX;
            return;
        }
        first = gr[0];
        at800 = gr[0x800 / 4];
        fence();
    }
    // Complete all prior context writes before the next command (batch TLBIVAL).
    void contextFence() const { fence(); }
    // ARM SMMUv2 AArch64 TLBIVAL (+0x620): VA[55:12] in bits 43:0, ASID in 63:48.
    // Leaf entries only; caller fences after the batch and before TLBSYNC (0x7f0).
    void tlbInvalidateLeaf(uint64_t value) {
        if (!cb) return;
#if defined(__aarch64__)
        __asm__ volatile("str %0, [%1]" :: "r"(value), "r"(cb + 0x620 / 4) : "memory");
#else
        cb[0x620 / 4] = uint32_t(value);
        cb[0x620 / 4 + 1] = uint32_t(value >> 32);
#endif
    }
    uint32_t contextRead(unsigned off) {
        if (!cb || (!config(off) && off != 0x7f4))
            return UINT32_MAX;
        auto v = cb[off / 4];
        fence();
        return v;
    }
    void writeContext64(unsigned off, uint64_t value) {
        if (cb && (off == 0x20 || off == 0x28)) {
#if defined(__aarch64__)
            __asm__ volatile("str %0, [%1]" :: "r"(value), "r"(cb + off / 4) : "memory");
#else
            // Host simulation uses a little-endian array of 32-bit words.
            cb[off/4]=uint32_t(value);
            cb[off/4+1]=uint32_t(value>>32);
#endif
            fence();
        }
    }
    uint64_t readContext64(unsigned off) {
        if (!cb || (off != 0x20 && off != 0x28))
            return UINT64_MAX;
#if defined(__aarch64__)
        uint64_t v;
        __asm__ volatile("ldr %0, [%1]" : "=r"(v) : "r"(cb + off / 4) : "memory");
#else
        uint64_t v=cb[off/4];
        v|=uint64_t(cb[off/4+1])<<32;
#endif
        fence();
        return v;
    }
};
} // namespace hesufs
