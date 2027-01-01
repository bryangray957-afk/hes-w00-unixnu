// SPDX-License-Identifier: BSD-2-Clause-Patent
// R168b uses a clipped area for UI routing. A full-size FP16 backing
// does not imply full damage. Select SYSMEM only for a legal, fully
// backed color surface. The SYSMEM emitter retains all commands including
// explicit wait/signal fences, scissor, blends and fragment barriers.
if (hes_wide && hes_ui_color && (wsMask & 2) && !wsDirect &&
    !fb_fetch_pre_vsc_demote && !high_tile_pre_vsc_demote && !use_hw_vsc &&
    !preferGmem1x && !raster_order_feedback && !facts.indirect && !facts.general_barrier &&
    facts.draws && facts.draws <= 8u && facts.has_pipe_bind && fused_spans.size() == 1u &&
    !gmem_lrz_eligible && !commands[ci].inline_args[3] &&
    HesTileBounds::color_bytes(rp) == 8u &&
    uint64_t(rp.render_width) * rp.render_height >= 2000000u &&
    rp.colors[0].layout == NM_LAYOUT_LINEAR &&
    rp.colors[0].load_action == NM_LOAD_ACTION_LOAD &&
    !pass_body_unsafe_for_multitile_gmem(ci, cur_end_ci) &&
    !pass_body_uses_multi_viewport(ci, cur_end_ci) && can_fallback_to_sysmem(rp)) {
    const auto &a = rp.colors[0];
    const uint64_t row = uint64_t(rp.render_width) * 8u;
    const auto &box = scissor_clip.rect;
    const uint64_t px = scissor_clip.active
        ? uint64_t(box.x1 - box.x0) * (box.y1 - box.y0)
        : uint64_t(rp.render_width) * rp.render_height;
    const bool sparse = scissor_clip.active && gmem_active_tiles &&
                        px && px <= 384u * 1024u / 8u;
    if (!(a.va & 63u) && !(a.stride_bytes & 63u) && a.stride_bytes >= row &&
        a.width >= rp.render_width && a.height >= rp.render_height &&
        a.size_bytes >= uint64_t(a.stride_bytes) * (rp.render_height - 1u) + row) {
        if (!is_fb_fetch_pass && (wsMask & 4) &&
            (sparse || (facts.draws <= 4u && plan.total_tiles > 1u))) {
            wsDirect = true;
            ++hes_work[2];
            ++hes_work[9];
        } else if (is_fb_fetch_pass && facts.fb_mask == 1u &&
                   !fb_fetch_gmem_unsupported &&
                   ((facts.draws == 1u && !facts.fb_barriers && facts.fb_before_barrier) ||
                    (sparse && (wsMask & 1) && facts.draws <= 4u && facts.fb_barriers <= 1u))) {
            // Keep overlapping full-size feedback in SRAM. For small
            // regions validate the linear descriptor separately. A failed
            // probe leaves both the original GMEM plan and counters intact.
            std::vector<uint32_t> packed;
            uint32_t n = 0;
            const char *saved = g_pm4_last_tag;
            if (pack_fb_fetch_descriptors(rp, nullptr, 1u, packed, n) && n == 1u) {
                fb_fetch_pre_vsc_demote = true;
                ++hes_work[3];
                ++hes_work[9];
            }
            g_pm4_last_tag = saved;
        }
    }
}
