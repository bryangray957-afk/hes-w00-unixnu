// HES VM16K backs one XNU page with four 4 KiB leaf translations.
// The CPU's TTBR1 alignment follows TG1, independently of VM backing.
static inline bool hesVm16kGeometry(const NativeAdrenoCpuState &s, size_t backing)
{
    return backing == 16384 && s.kernel_page_bytes == backing &&
        s.kernel_map_page_bytes == backing &&
        ((s.tcr >> 14) & 3u) == 0u && ((s.tcr >> 30) & 3u) == 2u &&
        (s.sctlr & 1u) && (s.ttbr1 & UINT64_C(0x0000fffffffff000)) &&
        !(s.ttbr1 & UINT64_C(0xffe));
}
