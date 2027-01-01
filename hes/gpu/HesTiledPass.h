// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once

namespace nm::pm4 {
// Only GMEM uses this policy. Texture tiling affects the transfer at the
// two ends of a tile, not the ordering between draws in on-chip memory.
struct HesTiledPass {
    uint32_t draws=0;
    bool prefix=false, pending=false, unsafe=false;
    void draw(bool reads) {
        // Admit either a run of readers or one normal draw followed by
        // readers. Keep the real fence before entering the latter run.
        if (!draws) prefix=!reads;
        else if (!reads) unsafe=true;
        pending=false;
        ++draws;
    }
    void edge() {
        if (!draws || pending) unsafe=true;
        pending=true;
    }
    static bool backed(const NmRenderPassBeginPayload &rp) {
        if (rp.color_count!=1 || rp.has_depth_stencil || rp.reserved>1 ||
            rp.sample_count>1 || rp.render_mode!=NM_RENDER_MODE_GMEM) return false;
        const auto &a=rp.colors[0];
        return a.pixel_format==NM_FMT_RGBA16_FLOAT && a.va && a.size_bytes &&
               a.width>=rp.render_width && a.height>=rp.render_height &&
               a.load_action==NM_LOAD_ACTION_LOAD && a.store_action==NM_STORE_ACTION_STORE &&
               !(a.flags & (NM_ATT_FLAG_HAS_RESOLVE_TARGET|NM_ATT_FLAG_HAS_UBWC_SLICE)) &&
               (a.layout==NM_LAYOUT_TILED_6_3 || a.layout==NM_LAYOUT_UBWC_4);
    }
    template<class Facts> bool ordered(const Facts &f) const {
        // Every edge must be the planner's overlap dependency. Explicit
        // barriers, consecutive fences and dangling edges keep the old path.
        return !unsafe && !pending && draws==f.draws && f.fb_mask==1 &&
               f.fb_barriers==f.ylp.autoEdges && f.fb_barriers<draws &&
               f.fb_barriers>uint32_t(prefix) && f.fb_before_barrier!=prefix;
    }
};
} // namespace nm::pm4
