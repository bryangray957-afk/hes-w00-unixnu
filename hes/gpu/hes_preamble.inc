// Only the length of the scratch stream enters compute_gmem_budget.
// The real preamble still uses the live attachment, CCU and visibility
// state. Include the complete attachment (including UBWC addressing) in
// the key, so a change cannot bypass layout validation.
struct HesBudgetEntry {
    NmRenderPassAttachmentDesc color;
    uint32_t width,height,samples,layers,limit;
    bool ordered;
    size_t words;
};
static thread_local HesBudgetEntry hes_budget_cache[8]{};
auto hes_measure_preamble = [&](const NmRenderPassBeginPayload &pass,
                                const NmA740GmemTilePlan &tiles,bool ordered,
                                const NmRenderPassAttachmentDesc *stencil,size_t &words) {
    static const bool disabled=[]{
        const char *v=std::getenv("HES_DISABLE_A840_PACKETS");
        return v && *v && *v!='0';
    }();
    const auto &color=pass.colors[0];
    const bool eligible=hes_estimate && !disabled && limits.chip_id==NM_ADRENO840_CHIP_ID &&
        !pass.has_depth_stencil && !stencil && pass.color_count==1u && color.va &&
        color.pixel_format!=NM_FMT_NONE && scratch_lim.max_dwords_per_ib>=2048u;
    // Tile offsets and strides affect values, never packet lengths.
    const unsigned hash=unsigned((color.va>>12)*0x9e3779b97f4a7c15ULL>>61);
    auto &e=hes_budget_cache[hash];
    if(eligible && e.words && e.width==pass.render_width && e.height==pass.render_height &&
       e.samples==pass.sample_count && e.layers==pass.reserved && e.ordered==ordered &&
       e.limit==scratch_lim.max_dwords_per_ib && !std::memcmp(&e.color,&color,sizeof(color))) {
        words=e.words;
#ifdef HES_TEST_PACKETS
        ++hes_measure_hits;
#endif
        return NM_EMIT_OK;
    }
    IbWriter probe(scratch_lim,std::move(tls_gmem_preamble_batch));
    auto status=probe.ensure_budget(640,0,0,NM_IB_SEG_CONTAINS_RENDER_PASS);
    if(status==NM_EMIT_OK)
        status=emit_gmem_pass_preamble(probe,pass,tiles,ordered,false,stencil);
    if(status==NM_EMIT_OK)status=probe.finish(tls_gmem_preamble_batch);
    if(status!=NM_EMIT_OK)return status;
    words=tls_gmem_preamble_batch.words.size();
    if(eligible){
        std::memcpy(&e.color,&color,sizeof(color));
        e.width=pass.render_width;e.height=pass.render_height;
        e.samples=pass.sample_count;e.layers=pass.reserved;
        e.ordered=ordered;e.limit=scratch_lim.max_dwords_per_ib;e.words=words;
    }
    return NM_EMIT_OK;
};
size_t hes_pre_words=0;
st=hes_measure_preamble(rp,plan,false,sep_stencil_ptr,hes_pre_words);
if(st!=NM_EMIT_OK)return st;
