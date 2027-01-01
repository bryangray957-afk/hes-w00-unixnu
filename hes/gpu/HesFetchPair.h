// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <cstring>

namespace nm::pm4 {
// A special case of the existing two-pass GMEM merge. The exact same
// single-sample color plane remains live in the tile between encoders.
// The second encoder may only fetch this attachment via color(0).
// Other descriptor reads, UAVs and visibility are checked by the caller.
struct HesFetchPair {
    static bool enabled() {
        static const bool on=[](){
            for (const auto *key : {"HES_DISABLE_A840_FB_PAIR", "HES_DISABLE_A840_PASS_CHAIN"}) {
                const auto *p=std::getenv(key);
                if (p && *p && *p!='0') return false;
            }
            return true;
        }();
        return on;
    }
    static bool plain(const NmCommandRecord &begin) {
        return !begin.inline_args[2] && !begin.inline_args[3] && !begin.inline_args[4] &&
               begin.payload_bytes==sizeof(NmRenderPassBeginPayload);
    }
    static bool edge(const NmCommandRecord &c) {
        // Only a per-pixel dependency inserted by the HES planner.
        return c.opcode==NM_CMD_BARRIER && !c.resource_count && !c.payload_bytes &&
               c.inline_args[0]==1 && !c.inline_args[1] && !c.inline_args[2] &&
               !c.inline_args[3] && c.inline_args[4]==HesTurnipPass::autoFetch;
    }
    static bool eligible(const NmRenderPassBeginPayload &rp) {
        const auto &a=rp.colors[0];
        return HesTileBounds::color_bytes(rp)==8 && a.pixel_format==NM_FMT_RGBA16_FLOAT &&
               a.load_action==NM_LOAD_ACTION_LOAD && a.size_bytes && a.sample_count<=1 &&
               !a.flags && a.width>=rp.render_width && a.height>=rp.render_height &&
               (a.layout==NM_LAYOUT_LINEAR || a.layout==NM_LAYOUT_TILED_6_3 ||
                a.layout==NM_LAYOUT_UBWC_4);
    }
    static bool same(const NmRenderPassBeginPayload &a, const NmRenderPassBeginPayload &b) {
        return eligible(b) && a.render_width==b.render_width && a.render_height==b.render_height &&
               a.sample_count==b.sample_count && a.reserved==b.reserved &&
               !std::memcmp(&a.colors[0],&b.colors[0],sizeof(a.colors[0]));
    }
    template<class Facts> static bool readers(const Facts &f) {
        return f.draws && f.has_pipe_bind && !f.indirect && !f.general_barrier &&
               f.ylp.trusted && f.ylp.allFetch && f.fb_mask==1 && f.fb_before_barrier &&
               (!f.fb_barriers || f.tiled.ordered(f));
    }
};
} // namespace nm::pm4
