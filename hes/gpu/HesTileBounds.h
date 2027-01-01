// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once

// Included after ib_writer.hpp. The planner still owns legality, the tiling
// geometry, and all dependency and alias checks. No commands are discarded.
namespace nm::pm4 {
struct HesTileBounds {
    using Rect = NmA740GmemClipRect;
    static constexpr uint32_t W = NM_A740_GMEM_ALIGN_W, H = NM_A740_GMEM_ALIGN_H;
    static constexpr uint32_t MaxTiles = 16;
    bool desktop = false;

    static uint32_t color_bytes(const NmRenderPassBeginPayload &rp) {
        if (rp.render_mode != NM_RENDER_MODE_GMEM || rp.color_count != 1 ||
            rp.has_depth_stencil || rp.reserved > 1 || rp.sample_count > 1 ||
            !rp.render_width || !rp.render_height) return 0;
        const auto &a = rp.colors[0];
        if (!a.va || a.store_action != NM_STORE_ACTION_STORE ||
            (a.load_action != NM_LOAD_ACTION_LOAD && a.load_action != NM_LOAD_ACTION_DONT_CARE))
            return 0;
        switch (a.pixel_format) {
        case NM_FMT_RGBA16_FLOAT: return 8;
        case NM_FMT_RGBA8_UNORM: case NM_FMT_RGBA8_UNORM_SRGB:
        case NM_FMT_BGRA8_UNORM: case NM_FMT_BGRA8_UNORM_SRGB: return 4;
        default: return 0;
        }
    }

    // Adapt NativeMetal's single_draw_load_store_prefers_sysmem to the
    // A840's six 128 KiB color CCUs. Limit small targets by bytes. A
    // one-draw linear post-process with discarded input can also go
    // directly to its destination without replay and a full resolve.
    template<class Facts>
    static bool direct(const NmRenderPassBeginPayload &rp, const NmA740GmemTilePlan &p,
                       const Facts &f) {
        if (!f.has_pipe_bind || !f.draws || f.indirect || f.fb_mask || f.fb_barriers ||
            f.general_barrier || f.fb_before_barrier) return false;
        const uint32_t bytes = color_bytes(rp);
        if (!bytes) return false;
        const auto &a = rp.colors[0];
        if (a.layout != NM_LAYOUT_LINEAR && a.layout != NM_LAYOUT_TILED_6_3 &&
            a.layout != NM_LAYOUT_UBWC_4) return false;
        if (a.layout == NM_LAYOUT_LINEAR) {
            const uint64_t row = uint64_t(rp.render_width) * bytes;
            if ((a.va & 63u) || (a.stride_bytes & 63u) || a.stride_bytes < row ||
                a.width < rp.render_width || a.height < rp.render_height ||
                a.size_bytes < uint64_t(a.stride_bytes) * (rp.render_height - 1u) + row)
                return false;
        }
        if (p.total_tiles == 1 && f.draws <= 6 &&
            uint64_t(rp.render_width) * rp.render_height <= 384u * 1024u / bytes) return true;
        return p.total_tiles > 1 && f.draws == 1 && a.layout == NM_LAYOUT_LINEAR &&
               a.load_action == NM_LOAD_ACTION_DONT_CARE;
    }

    // For linear LOAD+STORE, the old global bounding box can contain a
    // large gap between damage on opposite tiles. Accumulate independent
    // bounds while the original clip validator is already visiting draws.
    // Rectangles are half-open in framebuffer coordinates throughout.
    struct Tile { Rect extent, touched; };
    // Only [0,count) is live. begin initializes each live tile before
    // publishing count, including on reuse of the same scratch storage.
    Tile tiles[MaxTiles];
    uint32_t count = 0, columns = 0;

    void begin(const NmRenderPassBeginPayload &rp, const NmA740GmemTilePlan &p) {
        count = 0;
        if (p.total_tiles < 2 || p.total_tiles > (desktop ? MaxTiles : 4u) ||
            uint64_t(p.tile_count_x) * p.tile_count_y != p.total_tiles ||
            !p.bin_w || !p.bin_h || p.bin_w % W || p.bin_h % H ||
            !color_bytes(rp) || rp.colors[0].layout != NM_LAYOUT_LINEAR ||
            rp.colors[0].load_action != NM_LOAD_ACTION_LOAD ||
            p.resolve_w_aligned < rp.render_width || p.resolve_h_aligned < rp.render_height ||
            p.resolve_w_aligned % W || p.resolve_h_aligned % H ||
            uint64_t(p.bin_w) * p.tile_count_x < p.resolve_w_aligned ||
            uint64_t(p.bin_h) * p.tile_count_y < p.resolve_h_aligned ||
            p.resolve_w_aligned > 16384 || p.resolve_h_aligned > 16384) return;
        columns = p.tile_count_x;
        for (uint32_t y = 0; y < p.tile_count_y; ++y) {
            for (uint32_t x = 0; x < columns; ++x) {
                auto &t = tiles[y * columns + x];
                t.extent = {x * p.bin_w, y * p.bin_h,
                    std::min((x + 1) * p.bin_w, p.resolve_w_aligned),
                    std::min((y + 1) * p.bin_h, p.resolve_h_aligned)};
                t.touched = {};
            }
        }
        count = p.total_tiles;
    }

    void draw(uint32_t x0, uint32_t y0, uint32_t x1, uint32_t y1) {
        if (!count || x0 >= x1 || y0 >= y1) return;
        x0 &= ~(W - 1u); y0 &= ~(H - 1u);
        x1 = (x1 + W - 1u) & ~(W - 1u);
        y1 = (y1 + H - 1u) & ~(H - 1u);
        const auto &last = tiles[count - 1u].extent;
        if (!x0 && !y0 && x1 >= last.x1 && y1 >= last.y1) {
            count = 0;
            return;
        }
        bool full = true;
        for (uint32_t i = 0; i < count; ++i) {
            const auto &e = tiles[i].extent;
            auto &r = tiles[i].touched;
            if (x0 < e.x1 && x1 > e.x0 && y0 < e.y1 && y1 > e.y0) {
                const Rect part{std::max(e.x0, x0), std::max(e.y0, y0),
                                std::min(e.x1, x1), std::min(e.y1, y1)};
                if (!r.x1) r = part;
                else {
                    r.x0 = std::min(r.x0, part.x0); r.y0 = std::min(r.y0, part.y0);
                    r.x1 = std::max(r.x1, part.x1); r.y1 = std::max(r.y1, part.y1);
                }
            }
            full &= r.x0 == e.x0 && r.y0 == e.y0 && r.x1 == e.x1 && r.y1 == e.y1;
        }
        if (full) count = 0; // further draws cannot shrink the original clip
    }

    const Rect *clip(const Rect *original, uint32_t x, uint32_t y) const {
        if (!original || !count || x >= columns || y >= count / columns) return original;
        const auto &t = tiles[y * columns + x];
        const auto &r = t.touched;
        // An empty intervening tile must still execute the original stream.
        // Leave the existing iteration order, state resets and fences alone.
        if (!r.x1 || r.x0 < original->x0 || r.y0 < original->y0 ||
            r.x1 > original->x1 || r.y1 > original->y1) return original;
        const auto &e = t.extent;
        if (r.x0 == std::max(e.x0, original->x0) && r.y0 == std::max(e.y0, original->y0) &&
            r.x1 == std::min(e.x1, original->x1) && r.y1 == std::min(e.y1, original->y1))
            return original;
        return &r;
    }

    // Nominal linear LOAD + STORE area, not a count of DRAM transactions.
    uint64_t saved(const Rect &a, const Rect &b, uint32_t x, uint32_t y, unsigned cpp) const {
        const auto &e = tiles[y * columns + x].extent;
        const uint64_t before = uint64_t(std::min(e.x1, a.x1) - std::max(e.x0, a.x0)) *
                                 (std::min(e.y1, a.y1) - std::max(e.y0, a.y0));
        const uint64_t after = uint64_t(b.x1 - b.x0) * (b.y1 - b.y0);
        return (before - after) * 2 * cpp;
    }
};
} // namespace nm::pm4
