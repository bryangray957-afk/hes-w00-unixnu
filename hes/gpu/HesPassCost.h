// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once

// WindowServer only, validated A840 one-colour, single-sample passes.
// Compare a bounded estimate at plan time, before recording any tile IB.
// YLP e5a5983's Mesa 0007 counts destination reads as well as writes.
// Unlike the Mesa autotuner, use current scissors, never stale addresses
// or a history of transient surfaces. Uncertain cases keep the old route.
namespace nm::pm4 {
struct HesPassCost {
    uint32_t x=0,y=0,w=0,h=0;
    uint32_t x0=~0u,y0=~0u,x1=0,y1=0;
    uint64_t drawn=0;
    bool scissor=false,unknown=false,disjoint=true,thin_edges=true;
    static constexpr unsigned ListLimit=64;

    void set(const uint8_t *data,uint32_t bytes) {
        if (bytes!=sizeof(NmViewportScissorPayload)) { unknown=true; return; }
        NmViewportScissorPayload vp{};
        std::memcpy(&vp,data,sizeof(vp));
        if (vp.viewport_index || vp.viewport_count>1u) { unknown=true; return; }
        x=vp.scissor_x; y=vp.scissor_y; w=vp.scissor_w; h=vp.scissor_h;
        scissor=true;
    }
    void draw(uint32_t width,uint32_t height) {
        if (unknown || !width || !height || width>16384 || height>16384) return;
        const uint32_t a=scissor?x:0, b=scissor?y:0;
        if (a>=width || b>=height || (scissor && (!w || !h))) { unknown=true;return; }
        const uint32_t c=scissor?a+std::min(width-a,w):width;
        const uint32_t d=scissor?b+std::min(height-b,h):height;
        // A row must miss the entire envelope of all earlier draws.
        // This deliberately rejects holes and interleaved draw order.
        const bool clear=!drawn || a>=x1 || c<=x0 || b>=y1 || d<=y0;
        disjoint &= scissor && clear;
        // A few antialiased edge pixels can overlap the preceding row.
        // Charge the whole intersection with the previous envelope, even
        // its holes. A sparse list with one repeated hot spot must stay
        // tiled regardless of how far apart the first and last rows are.
        if (!scissor) thin_edges=false;
        else if (!clear && thin_edges) {
            const uint64_t dx=std::min(c,x1)-std::max(a,x0);
            const uint64_t dy=std::min(d,y1)-std::max(b,y0);
            thin_edges=8*dx*dy<=uint64_t(c-a)*(d-b);
        }
        x0=std::min(x0,a); y0=std::min(y0,b);
        x1=std::max(x1,c); y1=std::max(y1,d);
        drawn+=uint64_t(c-a)*(d-b);
    }
    // A sparse FP16 list with one automatic color(0) dependency can
    // use the normal SYSMEM descriptor and barrier path. Charge the extra
    // visibility transition: require at least 25% less scissor area than
    // the resolve box even after counting each overlapping draw in full.
    // No barrier is deleted or converted to a by-region fence here.
    template<class Facts>
    bool sparseFeedback(const NmRenderPassBeginPayload &rp,const Facts &f) const {
        if(unknown || !scissor || !drawn || x0>=x1 || y0>=y1 ||
           f.fb_mask!=1u || f.fb_barriers!=1u || f.ylp.autoEdges!=1u ||
           !f.ylp.trusted || f.general_barrier || f.indirect ||
           f.runs.invalid || f.runs.pending || f.runs.draws!=f.draws ||
           !f.runs.previous || f.draws<2u || f.draws>ListLimit ||
           rp.color_count!=1u || rp.colors[0].pixel_format!=NM_FMT_RGBA16_FLOAT ||
           rp.colors[0].load_action!=NM_LOAD_ACTION_LOAD ||
           uint64_t(rp.render_width)*rp.render_height<2000000u)return false;
        const uint64_t box=uint64_t(x1-x0)*(y1-y0);
        return box>=65536u && 4u*drawn<=3u*box;
    }

    // Nominal covered FP16 pixels, one count per emitted tile (not bytes
    // transported by the bus). Exclude resolve padding and culled tiles.
    static uint64_t pixels(const NmRenderPassBeginPayload &rp,const NmA740GmemTilePlan &p,
                           const NmA740GmemClipRect *clip,uint32_t x,uint32_t y) {
        uint32_t l=x*p.bin_w,t=y*p.bin_h;
        uint32_t r=std::min(l+p.bin_w,rp.render_width),b=std::min(t+p.bin_h,rp.render_height);
        if(clip){
            l=std::max(l,clip->x0);r=std::min(r,clip->x1);
            t=std::max(t,clip->y0);b=std::min(b,clip->y1);
        }
        return l<r && t<b?uint64_t(r-l)*(b-t):0;
    }

    bool direct(const NmRenderPassBeginPayload &rp, bool overwrite=false) const {
        const auto &a=rp.colors[0];
        if (unknown || !drawn || rp.color_count!=1u || rp.reserved>1u ||
            rp.has_depth_stencil || rp.sample_count>1u ||
            rp.render_mode!=NM_RENDER_MODE_GMEM || !a.va || !a.size_bytes ||
            (a.load_action!=NM_LOAD_ACTION_LOAD &&
             !(overwrite && a.load_action==NM_LOAD_ACTION_DONT_CARE)) ||
            a.store_action!=NM_STORE_ACTION_STORE ||
            (a.flags & (NM_ATT_FLAG_HAS_RESOLVE_TARGET|NM_ATT_FLAG_HAS_UBWC_SLICE)) ||
            a.width<rp.render_width || a.height<rp.render_height ||
            (a.va & 63u) || !a.stride_bytes || (a.stride_bytes & 63u)) return false;
        const uint32_t cpp=HesTileBounds::color_bytes(rp);
        if (!cpp || (a.pixel_format!=NM_FMT_RGBA16_FLOAT &&
                     a.pixel_format!=NM_FMT_BGRA8_UNORM &&
                     a.pixel_format!=NM_FMT_RGBA8_UNORM)) return false;
        if (a.layout==NM_LAYOUT_LINEAR) {
            const uint64_t row=uint64_t(a.width)*cpp;
            if (row>a.stride_bytes || uint64_t(a.stride_bytes)*(a.height-1u)+row>a.size_bytes)
                return false;
        } else if (a.layout==NM_LAYOUT_TILED_6_3) {
            if (nm_a740_validate_tiled63_surface(a.va,a.size_bytes,1u,a.width,a.height,
                a.stride_bytes,a.pixel_format,1u,1u,nullptr)!=NM_EMIT_OK) return false;
        } else if (a.layout==NM_LAYOUT_UBWC_4) {
            uint64_t pixels=0,flags=0;
            NmA740Ubwc4Layout layout{};
            if (nm_a740_resolve_att_ubwc4(&a,1u,&pixels,&flags,&layout)!=NM_EMIT_OK ||
                !pixels || !flags) return false;
        } else return false;
        // The single-draw discard path has no input tile to load. Never
        // use it for a framebuffer read, a clear or a second draw.
        // LOAD+STORE and destination-read+write both cost 2*cpp. Compare
        // Turnip's 10*sys <= 11*gmem + draw, conservatively charging every
        // draw a read even if the shader just overwrites its destination.
        const uint64_t box=uint64_t(x1-x0)*(y1-y0);
        return 9u*drawn<=11u*box;
    }
};
} // namespace nm::pm4
