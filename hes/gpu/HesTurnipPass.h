// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <cstddef>
// HES implementation of the YLP e5a5983 RenderPass / Draws policy.
// Work only with this pass's validated NativeMetal commands. Never cache
// an address, a pipeline binding or an output mask across submissions.
namespace nm::pm4 {
struct HesTurnipPass {
    // Distinguish a dependency synthesized for an overlapping draw from
    // an explicit Metal memory barrier. SYSMEM always honors both.
    static constexpr uint64_t autoFetch = 0x48455301ULL;
    uint32_t used = 0, autoEdges = 0;
    bool allFetch = true, trusted = true, bound = false;
    bool reads = false, hasDraw = false;

    void pipeline(const uint8_t *data, uint32_t bytes, uint32_t fetch, bool multiple) {
        bound = true;
        reads = fetch == 1;
        used |= fetch;
        if (!multiple) return;
        constexpr size_t a = sizeof(NmRenderPipelinePayload);
        constexpr size_t b = a + sizeof(NmRenderPipelineMrtExtPayload);
        constexpr size_t c = b + sizeof(NmRenderPipelineLinkageExtPayload);
        if (bytes < b) { trusted = false; return; }
        NmRenderPipelineMrtExtPayload p{};
        std::memcpy(&p, data + a, sizeof(p));
        if (p.mrt_count > 8) { trusted = false; return; }
        // A backend may use color 1 as the second source of a blend.
        // Keep it when linkage is absent or declares a dual source.
        if (bytes < c) { trusted = false; return; }
        uint32_t flags = 0;
        std::memcpy(&flags, data + b + offsetof(NmRenderPipelineLinkageExtPayload, flags), sizeof(flags));
        if (flags & NM_LINK_FLAG_DUAL_SRC_BLEND) { trusted = false; return; }
        for (unsigned i = 0; i < p.mrt_count; ++i) {
            const auto &m = p.mrts[i];
            // Treat every bound write mask as live, including shader
            // constant outputs (which can lack an output register).
            if (m.pixel_format != NM_FMT_NONE && (m.color_write_mask || m.blend_enable))
                used |= 1u << i;
        }
    }
    void draw() {
        trusted &= bound;
        allFetch &= reads && bound;
        hasDraw = true;
    }
    void edge(const NmCommandRecord &cmd) {
        if (hasDraw && !cmd.resource_count && !cmd.payload_bytes &&
            cmd.inline_args[0] == 1 && !cmd.inline_args[1] &&
            !cmd.inline_args[2] && !cmd.inline_args[3] && cmd.inline_args[4] == autoFetch)
            ++autoEdges;
    }
    uint32_t kept(const NmRenderPassBeginPayload &rp) const {
        unsigned n = rp.color_count;
        if (!trusted || !hasDraw || !(used & 1) || n < 2 || n > 8 ||
            (used >> n) || !rp.colors[0].va || rp.colors[0].pixel_format == NM_FMT_NONE)
            return n;
        // Only truncate the unused tail. Never renumber shader outputs,
        // remove an observable clear, or detach a resolve destination.
        while (n > 1 && !(used & (1u << (n - 1)))) {
            const auto &a = rp.colors[n - 1];
            if (a.flags & NM_ATT_FLAG_HAS_RESOLVE_TARGET) break;
            if (a.pixel_format != NM_FMT_NONE &&
                a.store_action != NM_STORE_ACTION_DONT_CARE &&
                !(a.store_action == NM_STORE_ACTION_STORE && a.load_action == NM_LOAD_ACTION_LOAD))
                break;
            --n;
        }
        return n;
    }
};
} // namespace nm::pm4
