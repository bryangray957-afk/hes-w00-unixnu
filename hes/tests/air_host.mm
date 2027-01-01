// This translation unit is built only by test-air-tiles.py. Resolve the
// recorded draw-state reference against a live host PSO, never an arbitrary
// address in the PM4 stream.
#if !NM_V2_HOST_TEST
#error Host mock required
#endif
#include "NativeAdrenoMetalV2.mm"

#if HES_TEST_QUARTZ
extern "C" bool hes_test_quartz_url(NSURL *url) {
    return hes_quartz_air(url).length == 2786032;
}
#endif

extern "C" unsigned hes_air_take_texture_event() {
    return nm_hes_texture_last.exchange(0, std::memory_order_relaxed);
}

extern "C" const uint32_t *hes_air_draw_state(id<MTLRenderPipelineState> state,
                                               uint64_t va, uint32_t words) {
    if (![state isKindOfClass:[NMV2RenderPipelineState class]]) return nullptr;
    NMV2RenderPipelineState *pso = (NMV2RenderPipelineState *)state;
    if (!words || (va & 3) || !pso->_sdsSlab || pso->_sdsVa != va || pso->_sdsDwords != words)
        return nullptr;
    const auto &res = pso->_sdsSlab->_res;
    if (!res.cpu_ptr || va < res.gpu_va) return nullptr;
    const uint64_t offset = va - res.gpu_va;
    if (offset > res.size_bytes || words > (res.size_bytes-offset)/4) return nullptr;
    return (const uint32_t *)((const uint8_t *)res.cpu_ptr + offset);
}
