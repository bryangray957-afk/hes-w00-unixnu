"""v31, HES A840 integration of the complete compositor allocation lifecycle.

Based on NativeMetal 2ff51c48d9 (v437, v500-v503) and UniXNU-baldur
R177p baldur-sync-fastpath. Apply only on top of the isolated v30 tree.
The BO request hint stays in Rust. It never enters the kernel ABI.
"""
import os
import shutil
import subprocess
from textwrap import indent
from hes_baldur import OBJC, ROOT, replace

STAMP='a840-ws-private-lifetime-v13'
SWITCH='HES_DISABLE_DESKTOP_POOL'
PRIVATE='HES_DISABLE_GPU_TEXTURES'


def registry(s):
    # Keep the physical size for residency and VA checks. A 2x backing
    # reused for a single slice must not look like a two-layer texture.
    a='    pub explicit_ubwc: Option<ExplicitUbwcMeta>,'
    s=replace(s,a,a+'''
    /// Single texture extent before or after a pool hit. Zero means unchanged.
    pub logical_size_bytes: u64,''')
    # Account and map the entire allocation. Keep the original image extent
    # when registering an oversized private BO, including on the quota retry.
    i=s.index('    pub fn register_resource(\n')
    j=s.index('        if descriptor.token.id == 0 {',i)
    signature=s[i:j]
    sized=replace(signature,'fn register_resource(', 'fn hes_register_resource(')
    sized=replace(sized,'        heap_range: Option<HeapSubRange>,',
                  '        heap_range: Option<HeapSubRange>,\n        logical_size_bytes: u64,')
    s=s[:j]+'''        self.hes_register_resource(descriptor, parent_token, heap_range, 0)
    }

'''+sized+'''        if logical_size_bytes > descriptor.gpu_addr.size_bytes ||
            (logical_size_bytes != 0 && (parent_token.is_some() || heap_range.is_some())) {
            return Err(ResourceError::InvalidToken);
        }
'''+s[j:]
    s=replace(s,'                explicit_ubwc: None,','                explicit_ubwc: None,\n                logical_size_bytes,')
    a=s.index('            let nlayers = if samples == 1',s.index('pub fn ubwc_flag_init_target'))
    b=s.index('            let can_clear = is_single_slice',a)
    body=replace(s[a:b],'desc.gpu_addr.size_bytes','eff_size',5)
    s=s[:a]+'''            let eff_size = if res.logical_size_bytes > 0
                && res.logical_size_bytes <= desc.gpu_addr.size_bytes
            {
                res.logical_size_bytes
            } else {
                desc.gpu_addr.size_bytes
            };
'''+body+s[b:]
    a='        entry.descriptor.stride_bytes = stride_bytes;\n        if layout == ImageLayout::Ubwc4 {'
    return replace(s,a,'''        entry.descriptor.stride_bytes = stride_bytes;
        entry.logical_size_bytes = min_size_bytes;
        entry.explicit_ubwc = None;
        if layout == ImageLayout::Ubwc4 {''')


def backend(s):
    a='fn hes_try_wc(ws: bool, flags: u32, req: &ResourceAllocRequest) -> bool {'
    s=replace(s,a,'''// NativeMetal NO_CPU_MAP, request-only. Never set for imported handles.
pub const HES_NO_CPU_MAP: u32 = 1 << 7;
fn hes_private(req: &ResourceAllocRequest) -> bool {
    req.visibility.capability_flags & HES_NO_CPU_MAP != 0 &&
        req.external_handle.is_none() &&
        req.kind == native_metal_schema::ResourceKind::Texture2D as u16 &&
        matches!(req.layout, x if x == native_metal_schema::ImageLayout::Ubwc4 as u16 ||
            x == native_metal_schema::ImageLayout::Linear as u16 ||
            x == native_metal_schema::ImageLayout::Tiled6_3 as u16) &&
        req.visibility.cpu_access_mask == 0
}

'''+a+'''
    if hes_private(req) { return false; }''')
    # The unlocked tunnel and locked recovery path must agree. Leave
    # handles at zero/None so rollback never unmaps an absent CPU view.
    i=s.index('pub fn execute_prepared_owned_alloc_tunnel_raw(')
    a=s.index('    let cmap_req = NativeAdrenoAbiBoCpuMap { handle };',i)
    b=s.index('    let writeback = u32::from(prep.owned_is_coherent);',a)
    s=s[:a]+'''    let (cpu_token, cpu_ptr) = if hes_private(&prep.req) {
        (0, core::ptr::null_mut())
    } else {
'''+indent(s[a:b].rstrip(), '    ')+'''
        (cpu_token, cpu_ptr)
    };
'''+s[b:]
    a=s.index('                let cmap_req = NativeAdrenoAbiBoCpuMap {\n                    handle: alloc_rep.handle,')
    b=s.index('                static PRIVATE_NONCOH:',a)
    s=s[:a]+'''                let (opt_ptr, opt_token) = if hes_private(req) {
                    (None, None)
                } else {
'''+indent(s[a:b].rstrip(), '    ')+'''
                    (Some(ptr), Some(cmap_rep.token))
                };
'''+s[b:]
    s=replace(s,'(alloc_rep.handle, Some(ptr), Some(cmap_rep.token), false, mode, flags)',
                '(alloc_rep.handle, opt_ptr, opt_token, false, mode, flags)')
    s=replace(s,'Some(mapped.cpu_token)','(mapped.cpu_token != 0).then_some(mapped.cpu_token)',2)
    s=replace(s,'Some(mapped.cpu_ptr)','(!mapped.cpu_ptr.is_null()).then_some(mapped.cpu_ptr)',2)
    a='    pub fn hes_can_prepare_texture(&self, tok: NmResourceToken, base: usize, size: u64) -> bool {'
    return replace(s,a,'''    pub fn hes_gpu_only(&self, tok: NmResourceToken) -> bool {
        self.bos.get(&tok.id).is_some_and(|bo|
            bo.token == tok && tok.kind == native_metal_schema::ResourceKind::Texture2D as u16 &&
            bo.as_generation == self.address_space_generation && !bo.is_imported &&
            bo.cpu_ptr.is_none() && bo.cpu_token.is_none() &&
            bo.descriptor.visibility.cpu_access_mask == 0)
    }

'''+a)


def bridge(s):
    a='    let want_gpu_private = (gpu_access_mask & 0x10) != 0 && host_import_addr == 0;'
    s=replace(s,a,a+'''
    // 0x80 is the private UBWC contract from the owned allocation path.
    // Explicit mip layouts carry levels and layers in request-only bits.
    // A failed shape check must not open a CPU view.
    // Both the optional capacity request and exact-size retry carry it.
    let private_ubwc = matches!(gpu_access_mask & 255, 0xb3 | 0xf3);
    let explicit_ubwc = private_ubwc && gpu_access_mask>>8 != 0;
    let no_cpu_map = want_gpu_private && (gpu_access_mask & 0x20) != 0 &&
        kind == native_metal_schema::ResourceKind::Texture2D as u16 && {
            use native_metal_schema::PixelFormat as P;
            let base=matches!(pixel_format, x if x == P::Rgba16Float as u16 ||
                x == P::Bgra8Unorm as u16 || x == P::Rgba8Unorm as u16);
            let color=base || matches!(pixel_format, x if x == P::Bgra8UnormSrgb as u16 ||
                x == P::Rgba8UnormSrgb as u16 || x == P::R8Unorm as u16 || x == P::Rg8Unorm as u16);
            if explicit_ubwc {
                let levels=(gpu_access_mask>>8)&15;
                let layers=gpu_access_mask>>12;
                layout == ImageLayout::Ubwc4 as u16 && levels>0 && (1..=2048).contains(&layers) &&
                    (levels>1 || layers>1) && gpu_access_mask & 0x40 == 0 &&
                    metal_plan::compute_ubwc4_layout(width,height,pixel_format,1,levels,layers)
                        .is_some_and(|u| u.pixel_pitch == stride_bytes &&
                            u.total_bo_bytes == size_bytes && u.flag_total_bytes != 0 &&
                            u.pixel_offset == u.flag_total_bytes && u.pixel_offset < size_bytes)
            } else if layout == ImageLayout::Ubwc4 as u16 {
                (base || private_ubwc) && [1u32,2,4].into_iter().any(|samples| {
                    (samples==1 || private_ubwc) &&
                    metal_plan::compute_ubwc4_layout(width,height,pixel_format,samples,1,1)
                        .is_some_and(|u| u.pixel_pitch == stride_bytes &&
                            u.total_bo_bytes == size_bytes && u.flag_total_bytes != 0 &&
                            u.flag_total_bytes == u64::from(u.flag_layer_size) &&
                            u.flag_total_bytes < size_bytes)
                })
            } else if layout == ImageLayout::Tiled6_3 as u16 {
                color && metal_plan::compute_tiled63_layout(width,height,pixel_format,1,1)
                    .is_some_and(|u| u.pixel_pitch == stride_bytes && u.total_bo_bytes == size_bytes)
            } else {
                let pitch=u64::from(stride_bytes);
                let rows=u64::from(height);
                layout == ImageLayout::Linear as u16 && color &&
                    (1..=16384).contains(&width) && (1..=16384).contains(&height) &&
                    pitch!=0 && pitch&63==0 && pitch>=metal_plan::format_tight_row_bytes(pixel_format,width) &&
                    (size_bytes==pitch*rows || size_bytes==pitch*((rows+3)&!3))
            }
        };
    if private_ubwc && (!no_cpu_map || layout != ImageLayout::Ubwc4 as u16) {
        return NM_V2_ERR_INVALID_ARG;
    }''')
    a='    let req = ResourceAllocRequest {\n        kind: if kind == 0 { ResourceKind::Buffer as u16 } else { kind },\n        size_bytes,'
    s=replace(s,a,'''    // Grow once per size class instead of once per animation step.
    // 0x40 is a local first-attempt hint stripped by req_gpu_access. Only
    // revalidated, owned, single-slice GPU textures can request headroom.
    let capacity = if no_cpu_map && (gpu_access_mask & 0x40) != 0 &&
        (1u64<<20..32u64<<20).contains(&size_bytes) {
        let step = (1u64 << size_bytes.ilog2()) >> 3;
        (size_bytes + step - 1) & !(step - 1)
    } else { size_bytes };
    let logical = if capacity > size_bytes { size_bytes } else { 0 };
'''+a.replace('        size_bytes,','        size_bytes: capacity,'))
    s=replace(s,'g.registry.register_resource(desc, None, None)',
              'g.registry.hes_register_resource(desc, None, None, logical)',2)
    s=replace(s,'            gpu_access_mask: req_gpu_access,\n            capability_flags: 0,',
                '''            gpu_access_mask: req_gpu_access,
            capability_flags: if no_cpu_map { backend_xnu_adreno::HES_NO_CPU_MAP } else { 0 },''')
    i=s.index('        // Backend initialized the 0xFF uncompressed UBWC flag plane')
    j=s.index('        g.telemetry.ubwc_alloc_count',i)
    s=s[:i]+'''        if no_cpu_map {
            // metal-plan emits the clear at first touch, or elides it for
            // a proven full-surface render clear. Only a successful submit
            // may retire the pending marker.
            g.registry.set_needs_ubwc_flag_init(desc.token.id, true);
        } else {
            g.root_dirty_byte_range.insert(desc.token.id, None);
            g.cache.mark_cpu_written(desc.token);
        }
'''+s[j:]
    a='    if !out_gpu_access_mask.is_null() {'
    s=replace(s,a,'''    if layout == ImageLayout::Ubwc4 as u16 && g.backend.hes_window_server() {
        if private_ubwc {
            hes_ubwc_note(if cpu_ptr.is_null() {0} else {1});
        } else if !cpu_ptr.is_null() {
            hes_ubwc_note(2);
        }
    }
'''+a)
    a='        let cleared = if bytes != 0 || base != 0 || flags != 0 {'
    s=replace(s,a,'''        if g.backend.hes_gpu_only(root_tok) {
            if base != 0 || bytes != 0 || flags != 0 || !matches!(sample_count,1|2|4) ||
               g.tiled_sample_counts.get(&tok.id).copied().unwrap_or(1) != sample_count ||
               tok != root_tok || g.is_view_token(tok.id) ||
               g.pending_bo_free_retries.iter().any(|t| *t == tok) {
                return NM_V2_ERR_INVALID_ARG;
            }
            let Ok(r) = g.registry.get_live(tok) else { return NM_V2_ERR_INVALID_ARG; };
            let desc = r.descriptor;
            let Some(u) = metal_plan::compute_ubwc4_layout(width,height,pixel_format,sample_count,1,1) else { return NM_V2_ERR_INVALID_ARG; };
            let logical = if r.logical_size_bytes != 0 { r.logical_size_bytes } else {
                desc.gpu_addr.size_bytes
            };
            if r.active_leases != 0 || r.parent_token.is_some() || r.heap_range.is_some() ||
                desc.gpu_addr.address_space_generation != g.backend.address_space_generation() ||
                desc.layout != ImageLayout::Ubwc4 as u16 || desc.width != width ||
                desc.height != height || desc.pixel_format != pixel_format ||
                desc.stride_bytes != stride_bytes || stride_bytes != u.pixel_pitch ||
                logical != u.total_bo_bytes || logical > desc.gpu_addr.size_bytes ||
                u.flag_total_bytes == 0 || u.flag_total_bytes != u64::from(u.flag_layer_size) ||
                u.flag_total_bytes >= logical {
                return NM_V2_ERR_INVALID_ARG;
            }
            g.registry.set_needs_ubwc_flag_init(tok.id, true);
            if g.backend.hes_window_server() {hes_ubwc_note(3);}
            return NM_V2_OK;
        }
'''+a)
    return s


def fetch_pair(s):
    """Extend the existing GMEM merge; keep its alias, IB and reset checks."""
    a='#include "HesFetchRuns.h"'
    s=replace(s,a,a+'\n#include "HesFetchPair.h"')
    s=replace(s,'auto pass_body_has_sync_or_uav_write = [&](uint32_t b_ci, uint32_t e_ci)',
              'auto pass_body_has_sync_or_uav_write = [&](uint32_t b_ci, uint32_t e_ci, bool allow_fetch=false)')
    a='op == NM_CMD_BARRIER || op == NM_CMD_WRITE_TIMESTAMP ||'
    s=replace(s,a,'''(op == NM_CMD_BARRIER && (!allow_fetch || !HesFetchPair::edge(commands[j]))) ||
                                    op == NM_CMD_WRITE_TIMESTAMP ||''')
    a='                        if (!hes_trimmed && !hes_ordered && cur_end_ci + 1u < hdr.command_count &&'
    s=replace(s,a,'''                        // Only a uniform, already ordered fetch pass can keep its
                        // tile live for a second encoder. Never extend a mixed run.
                        const bool hes_pair = hes_ordered && !hes_runs && hes_estimate && facts.tiled.ordered(facts) &&
                            !hes_trimmed && !body_recorded_with_sds && !body_sds_active && !gmem_lrz_eligible &&
                            cur_end_ci + 1u < hdr.command_count &&
                            commands[cur_end_ci+1u].opcode==NM_CMD_BEGIN_PASS &&
                            hw_vsc_disabled(limits.chip_id) && HesFetchPair::enabled() &&
                            HesFetchPair::plain(commands[ci]) && HesFetchPair::eligible(rp);
                        if (hes_pair) ++hes_work[20];
                        if (!hes_trimmed && (!hes_ordered || hes_pair) && cur_end_ci + 1u < hdr.command_count &&''')
    s=replace(s,'!pass_body_has_sync_or_uav_write(ci, end_ci) &&',
              '!pass_body_has_sync_or_uav_write(ci, end_ci, hes_pair) &&')
    a='                                    if (pass_body_has_sync_or_uav_write(next_ci, end2)) break;'
    s=replace(s,a,'''                                    if (hes_pair && (!HesFetchPair::plain(next_cmd) ||
                                        !HesFetchPair::same(rp, rp2) || resolve_mask2 ||
                                        pass_body_uses_multi_viewport(next_ci,end2) ||
                                        !HesFetchPair::readers(inspect_pass(next_ci,end2,false,1u)))) break;
                                    if (pass_body_has_sync_or_uav_write(next_ci, end2, hes_pair)) break;''')
    s=replace(s,'emit_gmem_pass_preamble(cand_pre_w, cand_rp, cand_plan)',
              'emit_gmem_pass_preamble(cand_pre_w, cand_rp, cand_plan, hes_pair)')
    a='                                    // Seam reset: exact Metal default render-encoder dynamic state'
    s=replace(s,a,'''                                    if (hes_pair) {
                                        // Start this new scratch IB with the same verified dirty
                                        // profile as P1. Never clear the live segment's state.
                                        cand_seam_p2_w.clear_dirty_domains();
                                        cand_seam_p2_w.set_pass_dirty_profile(true,false,false);
                                    }
'''+a)
    a='                                    PassInnerState p2_pstate{};'
    s=replace(s,a,a+'''
                                    if (hes_pair && s_st==NM_EMIT_OK) {
                                        // One real by-region dependency per replay at the seam,
                                        // after resetting dynamic state and before P2 fetches.
                                        // Failure discards only the scratch writer.
                                        cand_seam_p2_w.hes_slice_allowed=true;
                                        if (!cand_seam_p2_w.hes_use_slice()) break;
                                        s_st=cand_seam_p2_w.emit_a740_gmem_fb_fetch_barrier();
                                        p2_pstate.hes_ordered_body=true;
                                    }''')
    a='                                    cur_end_ci = end2;'
    s=replace(s,a,a+'\n                                    if (hes_pair) break;')
    a='fused_spans.size() == 1u && !gmem_has_oq && !run_hw_vsc &&'
    s=replace(s,a,'(fused_spans.size() == 1u || hes_pair) && !gmem_has_oq && !run_hw_vsc &&')
    a='                            batch_gmem_emitted += 1ULL;'
    s=replace(s,a,a+'\n                            if (hes_pair && fused_spans.size()==2u) ++hes_work[21];')
    return s


def short_feedback(s):
    """Keep the same A840 GMEM raster order across short desktop draw lists."""
    a='                        const bool hes_uniform = hes_tiled && hes_slice && facts.tiled.ordered(facts);'
    s=replace(s,a,'''                        static const bool hes_short_on = [](){
                            for (const char *name : {"HES_DISABLE_A840_SHORT_FEEDBACK",
                                                     "HES_DISABLE_A840_ORDERED_PREFIX"}) {
                                const auto *v=std::getenv(name);
                                if (v && *v && *v!='0') return false;
                            }
                            return true;
                        }();
                        const bool hes_original = hes_tiled && hes_slice && facts.tiled.ordered(facts);
                        const bool hes_short = !hes_original && hes_short_on && hes_runs_on &&
                            (hes_tiled || (hes_tile_order_on && rp.colors[0].layout==NM_LAYOUT_LINEAR &&
                             HesFetchPair::eligible(rp))) && hes_slice && hes_eligible && hes_estimate &&
                            !hes_trimmed && !resolve_mask && !oq_vis_va &&
                            cur_pass_oq.slots.empty() && hw_vsc_disabled(limits.chip_id) &&
                            facts.runs.compact(facts);
                        const bool hes_uniform = hes_original || hes_short;''')
    s=replace(s,'const bool hes_prefix = hes_prefix_on && hes_runs_on && hes_uniform &&',
              'const bool hes_prefix = hes_short || (hes_prefix_on && hes_runs_on && hes_original &&')
    a='facts.runs.eligible(facts) && facts.draws<=32u &&\n                            hw_vsc_disabled(limits.chip_id);'
    s=replace(s,a,a[:-1]+');')
    a='                                    if (hes_prefix && gmem_pstate.hes_saved_edges) ++hes_work[17];'
    return replace(s,a,'''                                    if (hes_short && gmem_pstate.hes_saved_edges)
                                        ++hes_work[22];
                                    else '''+a.lstrip())


def sparse_feedback(s):
    # Keep every normal SYSMEM fence, including the real transition into a
    # color(0) reader. Only change the choice of backing in the original
    # early route; reuse the same format, geometry and descriptor checks.
    a='                    bool hes_prepacked=false;'
    s=replace(s,a,a+'''
                    static const bool hes_sparse_on=[](){
                        const char *off=std::getenv("HES_DISABLE_A840_SPARSE_FEEDBACK");
                        return !off || !*off || *off=='0';
                    }();
                    const bool hes_sparse = hes_sparse_on && hes_estimate && hes_eligible &&
                        !hes_trimmed && !resolve_mask && !oq_vis_va && cur_pass_oq.slots.empty() &&
                        facts.cost.sparseFeedback(rp,facts);''')
    a='''                        (facts.draws<=8u || (facts.draws<=HesPassCost::ListLimit &&
                            (facts.cost.disjoint || (!facts.fb_mask && facts.cost.thin_edges)))) &&
                        !facts.fb_barriers && !hes_trimmed &&
                        (!facts.fb_mask || (facts.fb_mask==1u && facts.fb_before_barrier)) &&'''
    s=replace(s,a,'''                        (hes_sparse || ((facts.draws<=8u || (facts.draws<=HesPassCost::ListLimit &&
                            (facts.cost.disjoint || (!facts.fb_mask && facts.cost.thin_edges)))) &&
                            !facts.fb_barriers && !hes_trimmed &&
                            (!facts.fb_mask || (facts.fb_mask==1u && facts.fb_before_barrier)))) &&''')
    a='                            ++hes_work[facts.fb_mask?14:13];'
    s=replace(s,a,a+'\n                            if (hes_sparse) ++hes_work[23];')
    a='                                    if (hes_ordered) hes_work[12] += gmem_pstate.hes_saved_edges;'
    return replace(s,a,'''                                    if (hes_estimate && is_fb_fetch_pass && rp.color_count==1u &&
                                        rp.colors[0].pixel_format==NM_FMT_RGBA16_FLOAT &&
                                        uint64_t(rp.render_width)*rp.render_height>=3000000ull)
                                        hes_work[24]+=HesPassCost::pixels(rp,plan,tile_clip,tx,ty);
'''+a)


def display_lists(src):
    """Extend the v31 planner only in the isolated HES desktop build."""
    if not (src/'.hes-baldur-rev').is_file() or (src/'.git').exists():
        raise ValueError('expected isolated A840 stage')
    p=src/'cpp/pm4-a740/src/emitter.cpp'
    s=replace(p.read_text(),'if (cost && f.draws<8u) f.cost.draw(',
              'if (cost && f.draws<HesPassCost::ListLimit) f.cost.draw(')
    s=replace(s,'hes_estimate && hes_eligible && facts.draws<=8u &&',
              '''hes_estimate && hes_eligible &&
                        (facts.draws<=8u || (facts.draws<=HesPassCost::ListLimit &&
                            (facts.cost.disjoint || (!facts.fb_mask && facts.cost.thin_edges)))) &&''')
    s=replace(s,'facts.cost.direct(rp) && can_fallback_to_sysmem(rp)',
              '''facts.cost.direct(rp, !facts.fb_mask && facts.draws==1u && !resolve_mask &&
                            !oq_vis_va && cur_pass_oq.slots.empty()) && can_fallback_to_sysmem(rp)''')
    anchor='                        HesTileBounds hes_bounds;'
    s=replace(s,anchor,anchor+'''
                        hes_bounds.desktop = hes_estimate && hes_eligible && !hes_trimmed;''')
    # Reuse the existing 128-submit sample and count successful emissions
    # only. Entry 11 is the Turnip gap counter, unused by the v31 report.
    for name in ('g_hes_work','hes_work'):
        s=replace(s,' '+name+'[19]{};', ' '+name+'[25]{};')
    s=replace(s,'i < 19; ++i)\n            if (hes_work[i])',
              'i < 25; ++i)\n            if (hes_work[i])')
    a='                            ++hes_work[facts.fb_mask?14:13];'
    s=replace(s,a,a+'\n                            if (facts.draws>8u && facts.cost.disjoint) ++hes_work[19];')
    shutil.copyfile(ROOT/'hes/gpu/HesFetchPair.h',p.parent/'HesFetchPair.h')
    s=sparse_feedback(short_feedback(fetch_pair(s)))
    s+='''
#if NM_PM4_IS_GEN8
extern "C" void hes_a840_lists_take(uint16_t *counts) {
    for (unsigned i=0;i<2u;++i) {
        auto v=nm::pm4::g_hes_work[i?11:19].exchange(0,std::memory_order_relaxed);
        if (v>=256) v=256+((v-256)>>3);
        counts[i]=uint16_t(v>511?511:v);
    }
}
extern "C" void hes_a840_pairs_take(uint16_t *counts) {
    for (unsigned i=0;i<2u;++i) {
        auto v=nm::pm4::g_hes_work[20+i].exchange(0,std::memory_order_relaxed);
        if (v>=256) v=256+((v-256)>>3);
        counts[i]=uint16_t(v>511?511:v);
    }
}
extern "C" void hes_a840_route_take(uint16_t *counts) {
    for(unsigned i=0;i<2u;++i){
        auto v=nm::pm4::g_hes_work[23+i].exchange(0,std::memory_order_relaxed);
        if(i)v>>=22; // 4 Mi pixels. Quantize only the 128-submit sum.
        if(v>=256)v=256+((v-256)>>3);
        counts[i]=uint16_t(v>511?511:v);
    }
    uint16_t discarded[2];
    hes_a840_pairs_take(discarded);
}
extern "C" uint16_t hes_a840_short_take() {
    auto v=nm::pm4::g_hes_work[22].exchange(0,std::memory_order_relaxed);
    if (v>=256) v=256+((v-256)>>3);
    return uint16_t(v>511?511:v);
}
#endif
'''
    from hes_metal_packets import packets
    p.write_text(packets(p.parent.parent,s))
    g=p.with_name('gmem_a740.cpp')
    a='    for (uint32_t bw = tile_align_w; bw <= max_w; bw += tile_align_w) {'
    plan=(ROOT/'hes/gpu/HesTilePlan.h').read_text().replace('#pragma once','')
    g.write_text(plan+'\n'+replace(g.read_text(),a,'''    if (chip_id != NM_ADRENO840_CHIP_ID ||
        !hesSmallGrid(rp->render_width,rp->render_height,max_w,max_h,
                      tile_align_w,tile_align_h,max_pixels,prefer_wide_linear,
                      best_w,best_h,best_tiles))
''' + a))


def batched_residency(src,desktop):
    """NativeMetal 80333c5 resource arrays, on the existing encoder lifetime."""
    rev='2ff51c48d99817a3ae586108388e8a3af4cd219b'
    def read(name):
        return subprocess.check_output(['git','-C',ROOT/'NativeMetal','show',rev+':'+name],text=True)
    def between(s,a,b):
        start=s.index(a)
        return s[start:s.index(b,start)]
    ffi='rust/native-metal-v2-ffi/src/lib.rs'
    header='objc/NativeAdrenoMetalV2/NativeMetalV2FFI.h'
    for name,anchor,first,last in [
            (ffi,'#[unsafe(no_mangle)]\npub extern "C" fn nm_v2_batch_use_resource(',
             '#[repr(C)]\n#[derive(Clone, Copy)]\npub struct NmV2UseResourceItem {',
             '#[unsafe(no_mangle)]\npub extern "C" fn nm_v2_batch_set_compute_concurrent('),
            (header,'int32_t nm_v2_batch_use_resource(','typedef struct NmV2UseResourceItem {',
             'int32_t nm_v2_batch_set_compute_concurrent(')]:
        path=src/name
        old=path.read_text()
        path.write_text(replace(old,between(old,anchor,last),between(read(name),first,last)))

    def method(s,sig):
        start=s.index(sig)
        return s[start:s.index('\n}',start)+2]
    main=read(OBJC)
    for sig in ('static void nm_v2_apply_residency_allocs_to_batch(NmV2CommandBatch *batch,',
                '- (void)_replayDeclaredResourcesToCurrentBatch {',
                '- (void)useHeaps:(const id<MTLHeap> __nonnull [__nonnull])heaps\n'
                '           count:(NSUInteger)count\n          stages:(MTLRenderStages)stages {',
                '- (void)useResources:(const id<MTLResource> __nonnull [__nonnull])resources\n'
                '               count:(NSUInteger)count\n               usage:(MTLResourceUsage)usage\n'
                '              stages:(MTLRenderStages)stages {'):
        body=method(main,sig)
        if sig.startswith('- (void)useResources:'):
            # HES embeds the memo and scratch vector in the encoder. It has
            # no recyclable slot epoch or converted YCbCr companion object.
            assert '_ycbcrSourceTex' not in desktop and '_useMemo[32]' in desktop
            body=replace(body,'!_slots || ','')
            body=replace(body,'    const uint32_t curMemoEpoch = _slots->useMemoEpoch;\n','')
            body=replace(body,'            if (__builtin_expect(t->_ycbcrSourceTex != nil, 0)) {\n'
                         '                nm_v2_refresh_ycbcr_rgb_texture(t, _cmdBuf);\n            }\n','')
            body=replace(body,'                    memo.epoch == curMemoEpoch &&\n','',2)
            body=replace(body,'memo.epoch == curMemoEpoch &&\n                                  ','')
            body=replace(body,'            memo.epoch = curMemoEpoch;\n','')
            body=replace(body,'NMV2RenderUseMemoEntry &memo = _slots->useMemo','auto &memo = _useMemo',2)
            body=replace(body,'_slots->scratchPhysAcc','_scratchPhysAcc',6)
            assert '_slots' not in body and 'curMemoEpoch' not in body
        assert body.count('nm_v2_batch_use_resources_batch(')==1
        desktop=replace(desktop,method(desktop,sig),body)
    return desktop


def adapt(src):
    if not (src/'.hes-baldur-rev').is_file() or (src/'.git').exists():
        raise ValueError('expected isolated A840 stage')
    display_lists(src)
    subprocess.run(['git','apply','--whitespace=error',ROOT/'hes/gpu/hes-a840-retire.patch'],
                   cwd=src,check=True,env=dict(os.environ,GIT_CEILING_DIRECTORIES=str(src.parent)))
    for name,fn in [('metal-plan/src/resource.rs',registry),
                    ('backend-xnu-adreno/src/lib.rs',backend),
                    ('native-metal-v2-ffi/src/lib.rs',bridge)]:
        p=src/'rust'/name
        p.write_text(fn(p.read_text()))

    p=src/OBJC
    desktop=choose_private(cadence(dispatch(pacing(pool(batched_residency(src,p.read_text()))))))
    desktop=trace_drain(single_note(keep_targets(gap_clock(reserve_targets(private_color(desktop))))))
    from hes_metal_prefix import bounded
    desktop=bounded(desktop)
    a='extern "C" void hes_a840_cost_take(uint16_t *);'
    desktop=replace(desktop,a,a+'\nextern "C" void hes_a840_lists_take(uint16_t *);'
                    +'\nextern "C" void hes_a840_route_take(uint16_t *);'
                    +'\nextern "C" uint16_t hes_a840_short_take();')
    desktop=replace(desktop,'struct Work { uint16_t counts[10]; } work{};',
                    'struct Work { uint16_t counts[15]; } work{};')
    a='                work.counts[9]=cost[5];'
    p.write_text(replace(desktop,a,a+'\n                hes_a840_lists_take(work.counts+10);'
                        +'\n                hes_a840_route_take(work.counts+12);'
                        +'\n                work.counts[14]=hes_a840_short_take();'))
    bk=src/'rust/backend-xnu-adreno/src/lib.rs'
    ffi=src/'rust/native-metal-v2-ffi/src/lib.rs'
    bk.write_text(timers(bk.read_text()))
    ffi.write_text(trace_submit(allocation_wait(retirement(ffi.read_text())))+
                   '\n'+(ROOT/'hes/gpu/desktop_note.rs').read_text()+
                   '\n'+(ROOT/'hes/gpu/private_reuse.rs').read_text()+
                   '\n'+(ROOT/'hes/gpu/desktop_submit.rs').read_text())


def pool(s):
    a='static inline uint64_t nm_v2_owned_tex_pool_max_bytes(void) {'
    s=replace(s,a,'''// NativeMetal v500-v503. These are ceilings, with no eager reservation.
static bool hesDesktopPool(){
    static const bool enabled=[](){
        const char *e=getenv("HES_DISABLE_DESKTOP_POOL");
        return !(e && *e && *e!='0') && nm_v2_is_window_server_proc();
    }();
    return enabled;
}
static bool hesPrivateTextures(){
    static const bool enabled=[](){
        const char *e=getenv("HES_DISABLE_GPU_TEXTURES");
        return !(e && *e && *e!='0');
    }();
    return enabled;
}
static bool hesPrivateEnabled(){
    return hesPrivateTextures() && hesWsLive.load(std::memory_order_acquire) &&
           nm_v2_is_window_server_proc();
}
'''+a+'''
    if(hesDesktopPool())return HesTextureChoice::capacity;''')
    a='static inline size_t nm_v2_owned_tex_pool_max_count(void) {'
    s=replace(s,a,a+'\n    if(hesDesktopPool())return HesTextureChoice::entries;')
    a='static inline uint64_t nm_v2_owned_tex_pool_idle_ttl_ns(void) {'
    s=replace(s,a,a+'''
    if(hesDesktopPool())return nm_v2_is_xlarge_uma_macos()?10000000000ULL:8000000000ULL;''')
    s=replace(s,'ttlNs=6000000000','ttlNs=8000000000')
    s=replace(s,'bool hsPrepared=false, hsAttempted=false;','bool hsPrepared=false, hsAttempted=false, noCpuMap=false;')
    a='                    pooled.kind = NM_RES_TEXTURE_2D;'
    s=replace(s,a,a+'''
                    pooled.noCpuMap = !_res.cpu_ptr && _desc &&
                        ((_layout==NM_LAYOUT_UBWC_4 &&
                          (_desc.storageMode==MTLStorageModePrivate ||
                           _desc.storageMode==MTLStorageModeMemoryless)) ||
                         ((_layout==NM_LAYOUT_LINEAR || _layout==NM_LAYOUT_TILED_6_3) &&
                          _desc.storageMode==MTLStorageModePrivate &&
                          _desc.textureType==MTLTextureType2D && _hwSampleCount==1));''')
    s=replace(s,'if (!item.res.cpu_ptr || item.allocBytes >','if ((!item.res.cpu_ptr && !item.noCpuMap) || item.allocBytes >')
    s=replace(s,'(isTex && entry.res.cpu_ptr == nullptr) ||','(isTex && entry.res.cpu_ptr == nullptr && !entry.noCpuMap) ||')
    s=replace(s,'readyBytes:(uint64_t *)readyBytes','readyBytes:(uint64_t *)readyBytes\n                gpuPrivate:(BOOL)gpuPrivate',2)
    s=replace(s,'readyBytes:nullptr];','readyBytes:nullptr gpuPrivate:NO];',4)
    s=replace(s,'readyBytes:&hsReadyBytes]) {','readyBytes:&hsReadyBytes gpuPrivate:hsGpu]) {')
    # An unmapped BO may only satisfy requests guaranteed not to use a CPU
    # pointer. The reverse direction can use a prepared mapped BO.
    s=replace(s,'(!e.res.cpu_ptr || e.pixelFormat != pixelFormat','((!e.res.cpu_ptr && !(gpuPrivate && e.noCpuMap)) || e.pixelFormat != pixelFormat')
    s=replace(s,'e.kind != NM_RES_TEXTURE_2D || !e.res.cpu_ptr ||',
                'e.kind != NM_RES_TEXTURE_2D || (!e.res.cpu_ptr && !(gpuPrivate && e.noCpuMap)) ||')
    i=s.index('        // Size-bucketed texture BO reuse:')
    j=s.index('            auto bestIt = pool.end();',i)
    body=s[i:j].replace('allocBytes + 2 MiB','allocBytes + slack').replace('(2ULL << 20)','maxSlack')
    body=replace(body,'            const uint64_t maxBucketBytes =',
                 '''            const uint64_t maxSlack = hesDesktopPool() ? (8ULL << 20) : (2ULL << 20);
            const uint64_t maxBucketBytes =''')
    s=s[:i]+body+s[j:]
    a='        uint64_t hsReadyBytes=0;'
    s=replace(s,a,'''        // NativeMetal v437. Layout selection is finished. The ownership
        // test also applies to non-RT, memoryless, depth and startup work.
        const BOOL hsGpu = nm_v2_is_a840_chip(chipId) && hesPrivateTextures() &&
            isPrivOrMem && layers==1;
        const uint32_t hsGpuMask=hsGpu ? (texGpuMask|0xb0u) : texGpuMask;
'''+a)
    s=replace(s,'ubwc.pixel_pitch, 0, texGpuMask, nullptr, &info)', 'ubwc.pixel_pitch, 0, hsGpuMask, nullptr, &info)',2)
    # v437 also skips CPU views in the separate color mip/array branch.
    # The caller publishes explicit metadata before exposing this root.
    a='&ubwcMip) == NM_EMIT_OK) {\n            NmV2ResourceInfo info{};\n            int32_t arc = hesAllocTexture('
    s=replace(s,a,'''&ubwcMip) == NM_EMIT_OK) {
            const uint32_t hsMipMask = isPrivOrMem && nm_v2_is_a840_chip(chipId) &&
                hesPrivateTextures() ? (texGpuMask | 0xb0u | ((uint32_t)mips << 8) |
                                        ((uint32_t)layers << 12)) : texGpuMask;
            NmV2ResourceInfo info{};
            int32_t arc = hesAllocTexture(''')
    s=replace(s,'ubwcMip.base.pixel_pitch, 0, texGpuMask, nullptr, &info)',
              'ubwcMip.base.pixel_pitch, 0, hsMipMask, nullptr, &info)',2)
    s=replace(s,'if(!hsReuse) HesParallelReset::run','if(info.cpu_ptr && !hsReuse) HesParallelReset::run')
    return s


def pacing(s):
    from hes_baldur import additions,donor
    patch=donor('sync-fastpath')
    a=s.index('static std::atomic<uint64_t> gNmCaUpdateBeganNs{0};')
    b=s.index('\n',s.index('static std::atomic<uint64_t> gNmCaLastAskNs{0};',a))
    s=s[:a]+additions(patch,3300).rstrip()+s[b:]
    a=s.index('                const uint64_t askedNs = gNmCaLastAskNs.')
    b=s.index('                if (pthread_main_np()) {',a)
    s=s[:a]+indent(additions(patch,3400).rstrip(),'    ')+'\n'+s[b:]
    a=s.index('                gNmCaLastAskNs.store(')
    b=s.index('                if (grid <= 0.0 || !beganNs) return grid;',a)
    wake=additions(patch,3458)
    prefix=wake[:wake.index('            // Never push wakeup')]
    prefix=replace(prefix,'            if (gNmCaFreeWakeupDisabled.', '            nm_v2_ca_refresh_live_toggles(nowNs);\n            if (gNmCaFreeWakeupDisabled.')
    s=s[:a]+indent(prefix,'    ')+s[b:]
    a=s.index('                const double due = start + refresh - 0.0005;')
    b=s.index('            }));',a)
    return s[:a]+'''                const double due = start + effRefresh - 0.0005;
                if (now < due) return due < grid ? due : grid;
'''+indent(wake[wake.index('            // Never push wakeup'):].rstrip(),'    ')+'\n'+s[b:]


def dispatch(s):
    # Match Baldur's inline ownership rule. Never merge scheduled
    # callbacks. Ordered handlers still run on their serial executor.
    a='''            if (help && (item->_hasShadowAtCommit || item->_hasDirectCaptureWrite ||
                item->_hasScheduledHandlerAtomic.load(std::memory_order_acquire) ||'''
    s=replace(s,a,'''            if (help && (item->_hasShadowAtCommit || item->_hasDirectCaptureWrite ||
                (item->_hasScheduledHandlerAtomic.load(std::memory_order_acquire) &&
                 !(hesWsLive.load(std::memory_order_acquire) && nm_v2_is_window_server_proc())) ||''')
    # The legacy boot string may say 60 even at a measured 165 Hz.
    # Wait for a usable per-display sample before advancing a deadline.
    a=s.index('            double effRefresh = slot->estRefresh.load(')
    b=s.index('                const uint64_t beganNs = slot->beganNs.load(',a)
    s=s[:a]+'''            const double effRefresh = slot->estRefresh.load(std::memory_order_relaxed);
                if (!(effRefresh >= (1.0/240.0)-0.0002 && effRefresh <= (1.0/60.0)+0.0005)) return grid;
'''+s[b:]
    # Do not drive the idle loop from a stale begin timestamp.
    s=replace(s,'                if (now - start > 1.0) return grid;',
              '                if (now < start || now - start > 3.0*effRefresh) return grid;')
    s=replace(s,'static uint32_t nm_v2_ca_panel_hz(uint64_t nowNs) {',
              '[[maybe_unused]] static uint32_t nm_v2_ca_panel_hz(uint64_t nowNs) {')
    s=replace(s,'    uint64_t readyBytes=0, allocNs=0;', '''    uint64_t readyBytes=0, allocNs=0, gpuReuse=0, allocBytes=0, allocSplit=0;''')
    s=replace(s,'static inline int32_t hesAllocTexture(Args... args){',
              'static inline int32_t hesAllocTexture(NmV2Device *dev,uint16_t kind,uint64_t bytes,Args... args){')
    s=replace(s,'    const auto rc=nm_v2_resource_alloc_ex(args...);',
              '''    const auto rc=nm_v2_resource_alloc_ex(dev,kind,bytes,args...);
    if(c && hesCa==c && rc==NM_V2_OK)c->allocBytes+=bytes;''')
    a='                if (hsReuse && hesCa) hesCa->readyBytes+=hsBytes;'
    s=replace(s,a,a+'''
                if (hsGpu && !info.cpu_ptr && hesCa) hesCa->gpuReuse+=hsBytes;''')
    a='extern "C" uint64_t nm_hes_take_ws_traffic(void);'
    s=replace(s,a,a+'\nextern "C" uint64_t nm_hes_take_alloc_split(void);')
    s=replace(s,'        (void)nm_hes_take_ws_traffic();','        (void)nm_hes_take_ws_traffic();\n        (void)nm_hes_take_alloc_split();')
    a='                if (hsStart) hsCost.traffic=nm_hes_take_ws_traffic();'
    s=replace(s,a,a+'\n                if (hsStart) hsCost.allocSplit=nm_hes_take_alloc_split();')
    s=replace(s,'uint16_t words[22];','uint16_t words[26];')
    a='        v[21]=duration(cost.allocNs);'
    s=replace(s,a,a+'''
        v[22]=uint16_t((cost.gpuReuse>>19)<511 ? cost.gpuReuse>>19 : 511);
        v[23]=uint16_t((cost.allocBytes>>19)<511 ? cost.allocBytes>>19 : 511);
        v[24]=uint16_t(cost.allocSplit&511);
        v[25]=uint16_t((cost.allocSplit>>9)&511);''')
    a='                                nm_hes_stage(port, uint16_t(0x0400 + (i << 9) + slow.words[i]));'
    s=replace(s,a,a+'''
                            for (unsigned i=0;i<4;++i)
                                nm_hes_stage(port, uint16_t(0x6800 + (i << 9) + slow.words[i+22]));''')
    return s


def cadence(s):
    code=(ROOT/'hes/gpu/HesCaCadence.h').read_text().replace('#pragma once','')
    s=replace(s,'struct NmCaDispSlot {',code+"""
struct NmCaDispSlot {
    HesCaCadence::Starts hesStarts;
    std::atomic<uint64_t> hesFired{0};""")
    a='                    const uint64_t askedNs = slot->lastAskNs.load(std::memory_order_relaxed);'
    s=replace(s,a,a+'\n                    slot->hesStarts.begin(nowNs,!software);')
    s=replace(s,"""    (void)nowNs;
    return 0; // No panel-rate provider on HES.""","""    static HesCaCadence panel;
    return panel.rate(nowNs,[](){
        uint32_t value=0;
        size_t size=sizeof(value);
        return sysctlbyname("kern.hes_compositor_hz",&value,&size,nullptr,0)==0 &&
               size==sizeof(value) ? value : 0u;
    });""")
    a=s.index('                const double effRefresh = slot->estRefresh.load(')
    b=s.index('            }));',a)
    return s[:a]+"""                const bool primary=slot==gNmCaSlots && !gNmCaSlots[1].key.load(std::memory_order_acquire);
                const uint32_t hzNow=primary ? nm_v2_ca_panel_hz(nowNs) : 0u;
                return HesCaCadence::wake(grid,nowNs,slot->beganNs.load(std::memory_order_relaxed),
                    slot->estRefresh.load(std::memory_order_relaxed),hzNow,slot->hesFired,&slot->hesStarts);
"""+s[b:]


def retirement(s):
    # Baldur firmware has an optional mapped status page. HES normally
    # maps it, so allow the WS worker on that path too. Never defer if
    # thread creation failed. Teardown still joins before releasing BOs.
    a='    bg_free_thread: Mutex<Option<std::thread::JoinHandle<()>>>,'
    s=replace(s,a,a+'\n    bg_free_active: bool,')
    a='    let kernel_has_seed = backend.supports_submit_manifest_seed();'
    s=replace(s,a,a+'''
    #[cfg(all(any(target_os = "macos", target_os = "ios"), not(test), not(feature = "host-mock")))]
    let ws_worker = backend.hes_window_server();''')
    s=replace(s,'wait_fence_handle.is_some() && status_page_ptr.is_none() {',
              'wait_fence_handle.is_some() && (status_page_ptr.is_none() || ws_worker) {')
    a='        bg_free_thread: Mutex::new(bg_handle),'
    s=replace(s,a,'        bg_free_active: bg_handle.is_some(),\n'+a)
    s=replace(s,'let defer_non_ex = !d.disable_deferred_bo_free && d.status_page_ptr.is_none();',
              'let defer_non_ex = !d.disable_deferred_bo_free && d.bg_free_active;')
    return s+'''
#[unsafe(no_mangle)]
pub extern "C" fn nm_hes_take_alloc_split() -> u64 {
    backend_xnu_adreno::hes_take_alloc_split()
}
'''


def timers(s):
    a='    pub fn hes_gpu_only(&self, tok: NmResourceToken) -> bool {'
    s=replace(s,a,'    pub fn hes_window_server(&self) -> bool { self.is_ws_process }\n'+a)
    a='pub fn hes_take_ws_traffic() -> u64 {'
    s=replace(s,a,'''std::thread_local! {
    static HES_ALLOC_SPLIT: core::cell::Cell<[u64;6]> = const { core::cell::Cell::new([0;6]) };
}
pub fn hes_take_alloc_split() -> u64 {
    let [alloc, map, lock, cpu, view, kinds]=HES_ALLOC_SPLIT.with(|v| v.replace([0;6]));
    (alloc/250000).min(511) | ((map/250000).min(511)<<9)
        | ((lock/250000).min(511)<<18) | ((cpu/250000).min(511)<<27)
        | ((view/250000).min(511)<<36) | ((kinds & 511)<<45)
}
pub fn hes_alloc_elapsed(begin: Option<std::time::Instant>, idx: usize) {
    if let Some(t)=begin {
        let elapsed=t.elapsed().as_nanos() as u64;
        HES_ALLOC_SPLIT.with(|v| {
            let mut a=v.get();
            a[idx]=a[idx].saturating_add(elapsed);
            v.set(a);
        });
    }
}

'''+a)
    i=s.index('pub fn execute_prepared_owned_alloc_tunnel_raw(')
    j=s.index('pub struct PreparedBoFree',i)
    part=s[i:j]
    a='    let mut alloc_rep = NativeAdrenoAbiBoAllocReply::default();'
    part=replace(part,a,a+'''
    let timed = prep.req.kind == native_metal_schema::ResourceKind::Texture2D as u16;
    let started=timed.then(std::time::Instant::now);''')
    a='    let handle = alloc_rep.handle;'
    part=replace(part,a,'    hes_alloc_elapsed(started,0);\n'+a)
    a='        let cmap_req = NativeAdrenoAbiBoCpuMap { handle };'
    part=replace(part,a,'        let started=timed.then(std::time::Instant::now);\n'+a)
    a='        let cpu_token = cmap_rep.token;'
    part=replace(part,a,a+'\n        let view_start=timed.then(std::time::Instant::now);')
    a='        (cpu_token, cpu_ptr)\n    };'
    part=replace(part,a,'''        if let Some(t)=view_start {
            let wall=t.elapsed().as_nanos() as u64;
            let kind=match prep.req.layout {
                x if x==native_metal_schema::ImageLayout::Linear as u16 => 1,
                x if x==native_metal_schema::ImageLayout::Tiled6_3 as u16 => 2,
                x if x==native_metal_schema::ImageLayout::Ubwc4 as u16 => 4,
                _ => 0,
            };
            HES_ALLOC_SPLIT.with(|v| {
                let mut a=v.get();
                a[4]=a[4].saturating_add(wall);
                a[5]=((a[5] & 7) | kind) | ((a[5] + 8).min(511) & !7);
                v.set(a);
            });
        }
        hes_alloc_elapsed(started,3);
'''+a)
    a='    let (map_res, hes_checked_wc) = hes_map_texture('
    part=replace(part,a,'    let started=timed.then(std::time::Instant::now);\n'+a)
    a='    if let Err(e) = map_res {'
    part=replace(part,a,'    hes_alloc_elapsed(started,1);\n'+a)
    s=s[:i]+part+s[j:]
    i=s.index('    fn allocate_or_import(')
    j=s.index('    fn make_gpu_visible(',i)
    part=s[i:j]
    a='                let mut alloc_rep = NativeAdrenoAbiBoAllocReply::default();'
    part=replace(part,a,a+'''
                let timed=req.kind==native_metal_schema::ResourceKind::Texture2D as u16;
                let started=timed.then(std::time::Instant::now);''')
    a='                let (opt_ptr, opt_token) = if hes_private(req) {'
    part=replace(part,a,'                hes_alloc_elapsed(started,0);\n'+a)
    a='        let (mut map_res, hes_checked_wc) = hes_map_texture('
    part=replace(part,a,'''        let started=(!is_imported && req.kind==native_metal_schema::ResourceKind::Texture2D as u16)
            .then(std::time::Instant::now);
'''+a)
    a='            |r, out| self.transport.call_tunnel(method::BO_MAP, as_bytes(r), as_bytes_mut(out)),\n        );'
    part=replace(part,a,a+'\n        hes_alloc_elapsed(started,1);')
    return s[:i]+part+s[j:]


def choose_private(s):
    """Reuse GPU-only backings across private single-slice color layouts."""
    code=(ROOT/'hes/gpu/HesTextureChoice.h').read_text().replace('#pragma once','')
    a='static bool hesDesktopPool(){'
    s=replace(s,a,code+'''
extern "C" int32_t nm_hes_rebind_private(NmV2Device *,uint64_t,uint32_t,uint16_t,uint16_t,
    uint64_t,uint16_t,uint16_t,uint32_t,uint32_t,uint32_t,uint32_t);
static inline bool hesReusableColor(uint16_t fmt){
    return fmt==NM_FMT_RGBA16_FLOAT || fmt==NM_FMT_BGRA8_UNORM || fmt==NM_FMT_RGBA8_UNORM ||
           fmt==NM_FMT_BGRA8_UNORM_SRGB || fmt==NM_FMT_RGBA8_UNORM_SRGB ||
           fmt==NM_FMT_R8_UNORM || fmt==NM_FMT_RG8_UNORM;
}
'''+a)
    start=s.index('        for (auto it = pool.rbegin(); it != pool.rend(); ++it) {',
                  s.index('gpuPrivate:(BOOL)gpuPrivate {'))
    end=s.index('    }\n    if (found && needsRedescribe) {',start)
    original=s[start:end]
    assert 'Size-bucketed texture BO reuse:' in original and 'hsPrepared=bestIt' in original
    s=s[:start]+'''        if(gpuPrivate && kind==NM_RES_TEXTURE_2D){
            HesTextureChoice pick(allocBytes);
            const bool desktop=hesDesktopPool();
            const bool allowSwitch=desktop && sampleCount==1 && hesReusableColor(pixelFormat);
            auto selected=pool.end();
            for(auto it=pool.end();it!=pool.begin();){
                const auto &e=*--it;
                if(e.epoch!=_ownedBoPoolEpoch || e.kind!=kind)continue;
                if(!HesTextureChoice::unmapped(e))continue;
                if(e.layout!=layout && (!allowSwitch || e.sampleCount!=1 ||
                   !hesReusableColor(e.pixelFormat)))continue;
                if(!desktop && e.allocBytes>allocBytes && e.allocBytes-allocBytes>(2ULL<<20))continue;
                const bool exact=e.layout==layout && e.pixelFormat==pixelFormat &&
                    e.width==width && e.height==height && e.strideBytes==strideBytes &&
                    e.sampleCount==sampleCount;
                if(!pick.consider(e.allocBytes,e.layout==layout,exact))continue;
                selected=it;
                if(pick.optimal())break;
            }
            if(selected!=pool.end()){
                poppedInfo=selected->res;
                poppedEpoch=selected->epoch;
                poolBytes=poolBytes>=selected->allocBytes?poolBytes-selected->allocBytes:0;
                pool.erase(selected);
                found=YES;
                needsRedescribe=!pick.exact;
            }
        }else{
'''+indent(original,'    ')+'''        }
'''+s[end:]
    # Rebinding and the UBWC first-use marker must be one transaction.
    # A GPU-only hit never reaches the mapped reset/CPU-fill path.
    a='''    if (found && needsRedescribe) {
        const int32_t rrc = nm_v2_resource_redescribe_for_reuse('''
    s=replace(s,a,'''    const bool hsRebind=gpuPrivate && kind==NM_RES_TEXTURE_2D;
    if (found && (needsRedescribe || (hsRebind && layout==NM_LAYOUT_UBWC_4))) {
        const auto rebind=hsRebind ? nm_hes_rebind_private : nm_v2_resource_redescribe_for_reuse;
        const int32_t rrc = rebind(''')
    i=s.index('            // Do the pixel clear outside the device mutex.')
    j=s.index('        }\n        if (!gotBo) {',i)
    block=s[i:j]
    assert block.count('nm_hes_reset_ubwc_flags(')==1
    block=replace(block,'                if (hsGpu && !info.cpu_ptr && hesCa) hesCa->gpuReuse+=hsBytes;\n','')
    s=s[:i]+'''            if (hsGpu) {
                if (hesCa) hesCa->gpuReuse+=ubwc.total_bo_bytes;
                gotBo=YES;
            } else {
'''+indent(block,'    ')+'''            }
'''+s[j:]
    return s


def private_color(s):
    """NativeMetal v437 private linear/TILE6_3 targets, after layout selection."""
    a='static bool hesPrivateEnabled(){'
    pos=s.index('\n}',s.index(a))+2
    s=s[:pos]+'''
static inline bool hesPrivateColorRT(uint32_t chip, MTLTextureDescriptor *d, uint16_t fmt) {
    if(!nm_v2_is_a840_chip(chip) || !hesPrivateEnabled() ||
       d.storageMode!=MTLStorageModePrivate || d.textureType!=MTLTextureType2D ||
       !(d.usage & MTLTextureUsageRenderTarget) || (d.usage & MTLTextureUsagePixelFormatView) ||
       d.width>16384 || d.height>16384)return false;
    return fmt==NM_FMT_RGBA16_FLOAT || fmt==NM_FMT_BGRA8_UNORM || fmt==NM_FMT_RGBA8_UNORM ||
           fmt==NM_FMT_BGRA8_UNORM_SRGB || fmt==NM_FMT_RGBA8_UNORM_SRGB ||
           fmt==NM_FMT_R8_UNORM || fmt==NM_FMT_RG8_UNORM;
}
'''+s[pos:]
    a='    const uint32_t texGpuMask = (isPrivLinTex && sPrivNonCohLinTex) ? 0x13u : 3u;'
    pos=s.index(a)
    end=s.index('    if (!gotBo) {',pos)
    linear=replace(s[pos:end],a,'''    // Older shared objects, small slabs, offsets, arrays and CPU
    // callers keep their original CPU-visible path. No change to pitch.
    const BOOL hsLinear=sampleCount==1 && zOrLayers==1 && mips==1 && !offset &&
        bpr<=UINT32_MAX && !(bpr&63u) && totalBytes==paddedSliceBytes &&
        hesPrivateColorRT(chipId,desc,fmt);
    const uint32_t texGpuMask = hsLinear ? 0x33u :
        ((isPrivLinTex && sPrivNonCohLinTex) ? 0x13u : 3u);''')
    linear=replace(linear,'gpuPrivate:NO];','gpuPrivate:hsLinear];')
    linear=replace(linear,'if (gotBo && !info.cpu_ptr) {',
                   '''if(gotBo && hsLinear && !info.cpu_ptr && hesCa)hesCa->gpuReuse+=totalBytes;
    if (gotBo && !info.cpu_ptr && !hsLinear) {''')
    s=s[:pos]+linear+s[end:]

    # This color branch did not return its retired textures to the pool.
    # The depth/stencil and mip branches above it have different lifetimes.
    pos=s.index('            NmV2ResourceInfo info{};',s.index('    // v264: Single-mip, single-slice 2D color'))
    end=s.index('                nm_v2_log_tex_layout("st_t63"',pos)
    piece=s[pos:end]
    a=piece.index('            int32_t arc = hesAllocTexture(')
    b=piece.index('            if (arc == NM_V2_OK) {',a)
    fresh=replace(piece[a:b],'int32_t arc = hesAllocTexture(','arc = hesAllocTexture(')
    fresh=replace(fresh,'tiled.pixel_pitch, 0, texGpuMask, nullptr, &info);',
                  'tiled.pixel_pitch, 0, hsMask, nullptr, &info);',2)
    fresh=replace(fresh,'                info = NmV2ResourceInfo{};',
                  '''                poolEpoch = pooled ? [st _currentOwnedBoPoolEpoch] : 0ULL;
                info = NmV2ResourceInfo{};''')
    piece=piece[:a]+'''            const BOOL hsTile=hesPrivateColorRT(chipId,desc,fmt);
            const uint32_t hsMask=hsTile ? 0x33u : texGpuMask;
            // Single-slice TILE6_3 used to destroy every CPU-visible backing.
            // Preserve the original map/cache contract. Never convert a
            // shared texture to GPU-only or skip its initial clear.
            const BOOL hsView=!hsTile && hesDesktopPool() && nm_v2_is_a840_chip(chipId) &&
                desc.textureType==MTLTextureType2D && !isBc && !isDepthStencil &&
                (desc.storageMode==MTLStorageModeShared || desc.storageMode==MTLStorageModePrivate) &&
                texGpuMask==3u && tiled.total_bo_bytes<=HesTextureChoice::large;
            const BOOL pooled=(hsTile || hsView) && !skipPrivPool && tiled.total_bo_bytes>=kNMV2OwnedPoolTexMinBytes &&
                tiled.total_bo_bytes<=nm_v2_owned_tex_pool_max_single_bytes();
            uint64_t poolEpoch=0;
            int32_t arc=NM_V2_OK;
            BOOL hsHit=pooled && [st _popOwnedBoForKind:NM_RES_TEXTURE_2D allocBytes:tiled.total_bo_bytes
                layout:NM_LAYOUT_TILED_6_3 pixelFormat:fmt width:(uint32_t)desc.width
                height:(uint32_t)desc.height strideBytes:tiled.pixel_pitch sampleCount:1
                outInfo:&info outEpoch:&poolEpoch readyBytes:nullptr gpuPrivate:hsTile];
            if(hsHit && hsView){
                HesCaScope reset(HesCaCost::Reset);
                hsHit=info.cpu_ptr && info.size_bytes>=tiled.total_bo_bytes;
                if(hsHit){
                    memset(info.cpu_ptr,0,(size_t)tiled.total_bo_bytes);
                    hsHit=nm_v2_resource_mark_cpu_written(st->_dev,info.token_id,info.token_generation,
                                                        info.token_kind,info.token_flags)==NM_V2_OK;
                }
                if(!hsHit){
                    nm_v2_resource_destroy(st->_dev,info.token_id,info.token_generation,
                                           info.token_kind,info.token_flags);
                    info=NmV2ResourceInfo{};
                }
            }
            if(hsHit && hesCa && !info.cpu_ptr)hesCa->gpuReuse+=tiled.total_bo_bytes;
            if(!hsHit){
                poolEpoch=pooled ? [st _currentOwnedBoPoolEpoch] : 0ULL;
'''+indent(fresh,'    ')+'''            }
'''+piece[b:]+'''                if(pooled && poolEpoch){
                    tex->_ownedPoolEpoch=poolEpoch;
                    tex->_ownedPoolAllocBytes=info.size_bytes<tiled.total_bo_bytes ?
                        tiled.total_bo_bytes : info.size_bytes;
                }
'''
    return s[:pos]+piece+s[end:]


def reserve_targets(s):
    """Only widen the first request. Keep the exact-size reclaim retry."""
    for pitch,mask,eligible in [('ubwc.pixel_pitch','hsGpuMask','hsGpu && poolEligible'),
                                ('tiled.pixel_pitch','hsMask','hsTile && pooled'),
                                ('(uint32_t)bpr','texGpuMask','hsLinear && poolEligible')]:
        a=f'{pitch}, 0, {mask}, nullptr, &info)'
        assert s.count(a)==2,(a,s.count(a))
        b=f'{pitch}, 0, {mask} | (({eligible} && hesDesktopPool()) ? 0x40u : 0u), nullptr, &info)'
        s=s.replace(a,b,1)
    return s


def gap_clock(s):
    """Compare host-thread CPU time with the gap between CA updates."""
    s=replace(s,'uint16_t words[26];','uint16_t words[27];')
    s=replace(s,'    uint64_t previous=0, reported=0;','    uint64_t previous=0, reported=0, priorCPU=0;')
    s=replace(s,'uint64_t cpu,const HesCaCost &cost){','uint64_t cpu,const HesCaCost &cost,uint64_t cpuAtEnd){')
    a='        const uint64_t gap=previous?begin-previous:0;'
    s=replace(s,a,a+'''
        const auto gapCPU=previous && priorCPU && cost.cpuAtStart>=priorCPU ?
            cost.cpuAtStart-priorCPU : UINT64_MAX;
        priorCPU=cpuAtEnd;''')
    a='        v[25]=uint16_t((cost.allocSplit>>9)&511);'
    s=replace(s,a,a+'''
        v[26]=gapCPU<=gap+250000 ? duration(gapCPU) : 511;''')
    a='                if (hsStart) hesUpdateTime.finish(hsStart, hsDrain, hsPosted, clock_gettime_nsec_np(CLOCK_UPTIME_RAW), hsCpu, hsCost);'
    s=replace(s,a,'''                if (hsStart) {
                    const auto cpuAtEnd=clock_gettime_nsec_np(CLOCK_THREAD_CPUTIME_ID);
                    hesUpdateTime.finish(hsStart,hsDrain,hsPosted,clock_gettime_nsec_np(CLOCK_UPTIME_RAW),hsCpu,hsCost,cpuAtEnd);
                }''')
    a='                            for (unsigned i=0;i<4;++i)\n                                nm_hes_stage(port, uint16_t(0x6800 + (i << 9) + slow.words[i+22]));'
    return replace(s,a,a.replace('i<4','i<5'))


def keep_targets(s):
    """Consume an already-retired private target before sweeping busy tokens."""
    # The detached prefill holds a byte charge, but has no slot in the
    # container. Leave both accounting checks at the original insertion.
    for name,enabled,args in [
        ('_idleOwnedTexBos','hesDesktopPool()',
         '_idleOwnedTexBoBytes,item,kNMV2OwnedTexPoolMaxCount-_hsReady.count(),nm_v2_owned_tex_pool_max_bytes(),toDestroy'),
        ('pool','isTex && hesDesktopPool()','poolBytes,stamped,maxCnt,maxBytes,evicted')
    ]:
        victim='                    const NMV2PooledOwnedBo victim = '+name+'.front();'
        assert s.count(victim)==1
        pos=s.rindex('                while (!'+name+'.empty() &&',0,s.index(victim))
        s=s[:pos]+f'''                bool hsFits=true;
                if({enabled}){{
                    hsFits=HesTextureChoice::makeRoom({name},{args},_hsReady.reserved);
                }}else '''+s[pos:].lstrip()
        check='                if ('+name+'.size()'
        where=s.index(check,s.index(victim))
        s=s[:where]+s[where:].replace(check,'                if (hsFits && '+name+'.size()',1)
    a=s.index('        for (auto it = _idleOwnedTexBos.begin(); it != _idleOwnedTexBos.end(); ) {')
    b=s.index('        for (auto it = _idleOwnedBos.begin();',a)
    trim=s[a:b]
    assert trim.count('kNMV2OwnedTexPoolIdleTtlNs')==3
    trim=trim.replace('kNMV2OwnedTexPoolIdleTtlNs','hsTTL')
    anchor='            const NMV2PooledOwnedBo &e = *it;'
    trim=replace(trim,anchor,anchor+'''
            const bool retain=hsRemaining.retain(e);
            const uint64_t hsTTL=retain ? HesTextureChoice::holdNs : kNMV2OwnedTexPoolIdleTtlNs;''')
    s=s[:a]+'''        HesTextureChoice::Remaining hsRemaining(_idleOwnedTexBos,hesDesktopPool());
'''+trim+s[b:]
    i=s.index('                gpuPrivate:(BOOL)gpuPrivate {')
    a=s.index('    if (_hasPendingOwnedBos.load',i)
    b=s.index('    BOOL found = NO;',a)
    s=s[:a]+'''    const bool hsFirst=kind==NM_RES_TEXTURE_2D && hesDesktopPool();
    if(!hsFirst && _hasPendingOwnedBos.load(std::memory_order_acquire))
        [self _reapPendingOwnedBos];
'''+s[b:]
    a=s.index('    NMV2_LOCK_RAW(_ownedBoPoolLock) {',a)
    b=s.index('    const bool hsRebind=gpuPrivate',a)
    s=s[:a]+'''    for(unsigned pass=0;;++pass){
'''+indent(s[a:b],'    ')+'''        // A miss gets one reap and retry. Never call Rust or drop BOs
        // with the pool locked. A hit has no dependency on busy entries.
        if(found || !hsFirst || pass || !_hasPendingOwnedBos.load(std::memory_order_acquire))break;
        [self _reapPendingOwnedBos];
    }
'''+s[b:]
    return s


def allocation_wait(s):
    """Count the two device-lock acquisitions separately from kernel time."""
    a=s.index('        let unlocked_res = if let Some((connect, selector)) = unlocked_tunnel {',
              s.index('fn resource_alloc_impl('))
    b=s.index('        let unlocked_res: Option<Result<',a)
    body=s[a:b]
    for name,action in [('g0','g0.last_error.clear();'),('g1','match g1.backend.finish_prepared_owned_alloc(prep, outcome) {')]:
        start=body.index('let Ok(mut '+name+') = d.inner.lock()')
        pos=body.index(action,start)
        pad=' '*(start-body.rfind('\n',0,start)-1)
        body=body[:start]+'''let hes_wait=(req.kind==native_metal_schema::ResourceKind::Texture2D as u16)
'''+pad+'    .then(std::time::Instant::now);\n'+pad+body[start:pos]+'''backend_xnu_adreno::hes_alloc_elapsed(hes_wait,2);
'''+pad+body[pos:]
    return s[:a]+body+s[b:]


def trace_submit(s):
    i=s.index('fn batch_commit_impl(')
    j=s.index('\n}',i)
    body=s[i:j]
    for stage,anchor in enumerate((
            '        let next_id = d.next_batch_id.fetch_add(1, Ordering::Relaxed);',
            '        // Phase 2 (UNLOCKED): Serialize wire batch',
            '        // Lock ordering: acquire `submit_ioctl_lock` BEFORE `d.inner`',
            '        d.drain_pending_cpu_writes(&mut g);\n\n        // Mirror view cache transitions',
            '                    let outcome = backend_xnu_adreno::execute_prepared_submit_tunnel_raw(',
            '                    g = match d.inner.lock() {')):
        text='let mut hes_phase=hes_submit_cost::Submit::begin();' if not stage else f'hes_phase.advance({stage});'
        body=replace(body,anchor,anchor[:len(anchor)-len(anchor.lstrip())]+text+'\n'+anchor)
    return s[:i]+body+s[j:]


def trace_drain(s):
    a='struct HesCaCost {'
    s=replace(s,a,(ROOT/'hes/gpu/HesCaWake.h').read_text().replace('#pragma once','')+'''
extern "C" uint64_t nm_hes_begin_drain(void);
extern "C" void nm_hes_end_drain(uint64_t,uint16_t *);
static thread_local HesCaWake hesWakeTime;
static thread_local uint64_t *hesDrainWait=nullptr;
'''+a+'''
    HesCaWake wake{};
    uint64_t mainDrainNs=0,waitDrainNs=0;
    uint16_t phases[6]{};
''')
    s=replace(s,'uint16_t words[29];','uint16_t words[44];')
    a='        const uint64_t gap=previous?begin-previous:0;'
    s=replace(s,a,'        const uint64_t before=previous;\n'+a)
    a='        v[28]=uint16_t((cost.allocSplit>>27)&511);'
    s=replace(s,a,a+'''
        cost.wake.write(before,begin,v+29);
        v[34]=duration(cost.mainDrainNs);
        v[35]=duration(cost.waitDrainNs);
        for(unsigned i=0;i<6;++i)v[36+i]=cost.phases[i];
        v[42]=uint16_t((cost.allocSplit>>36)&511);
        v[43]=uint16_t((cost.allocSplit>>45)&511);''')
    a='                        hesUpdateCost.start(clock_gettime_nsec_np(CLOCK_THREAD_CPUTIME_ID));'
    s=replace(s,a,a+'''
                        hesUpdateCost.wake=hesWakeTime;
                        hesWakeTime={};''')
    a='                return HesCaCadence::wake(grid,nowNs,slot->beganNs.load(std::memory_order_relaxed),'
    s=replace(s,a,a.replace('return ','const double requested='))
    a='                    slot->estRefresh.load(std::memory_order_relaxed),hzNow,slot->hesFired,&slot->hesStarts);'
    s=replace(s,a,a+'''
                if(primary)hesWakeTime.ask(nowNs,requested);
                return requested;''')
    a='                nm_v2_ws_drain_pending_submits();'
    s=replace(s,a,'''                auto *outerWait=hesDrainWait;
                const auto phaseStart=hsStart?nm_hes_begin_drain():0;
                if(hsStart)hesDrainWait=&hsCost.waitDrainNs;
'''+a+'''
                hesDrainWait=outerWait;''')
    a='                const uint64_t hsPosted = hsStart ? clock_gettime_nsec_np(CLOCK_UPTIME_RAW) : 0;'
    s=replace(s,a,a+'''
                if(hsStart){
                    const auto cpuNow=clock_gettime_nsec_np(CLOCK_THREAD_CPUTIME_ID);
                    hsCost.mainDrainNs=cpuNow>=hsCpu?cpuNow-hsCpu:0;
                    if(hsPosted>=hsDrain+1500000)nm_hes_end_drain(phaseStart,hsCost.phases);
                }''')
    a='                    hesUpdateTime.finish(hsStart,hsDrain,hsPosted,clock_gettime_nsec_np(CLOCK_UPTIME_RAW),hsCpu,hsCost,cpuAtEnd);'
    s=replace(s,a,a+'\n                    hesWakeTime={};')
    i=s.index('- (void)_hesDrain:(BOOL)help {')
    j=s.index('\n}',i)
    body=s[i:j]
    for pad in (' '*12,' '*16):
        a='\n'+pad+'[_queueCond wait];'
        body=replace(body,a,'\n'+pad+'const auto waitStart=hesDrainWait?clock_gettime_nsec_np(CLOCK_UPTIME_RAW):0;'+a+
                     '\n'+pad+'if(waitStart && hesDrainWait)*hesDrainWait+=clock_gettime_nsec_np(CLOCK_UPTIME_RAW)-waitStart;')
    return s[:i]+body+s[j:]


def single_note(s):
    a='extern "C" uint64_t nm_hes_take_alloc_split(void);'
    s=replace(s,a,a+'\nextern "C" void nm_hes_desktop_note(NmV2Device *,const uint16_t *,const uint16_t *);')
    s=replace(s,'uint16_t words[27];','uint16_t words[29];')
    a='        v[26]=gapCPU<=gap+250000 ? duration(gapCPU) : 511;'
    s=replace(s,a,a+'''
        v[27]=uint16_t((cost.allocSplit>>18)&511);
        v[28]=uint16_t((cost.allocSplit>>27)&511);''')
    i=s.index('                const auto slow = hesUpdateTime.take();')
    j=s.index('            }\n        }\n#endif',i)
    assert 'slow.words[i+22]' in s[i:j]
    return s[:i]+'''                const auto slow = hesUpdateTime.take();
                NMV2BackendBox *box=self->_backendBox;
                dispatch_async(dispatch_get_global_queue(QOS_CLASS_UTILITY,0), ^{
                    if(box && box->_dev){
                        const bool fresh=HesCaReport::fresh(slow,clock_gettime_nsec_np(CLOCK_UPTIME_RAW));
                        if(hsPeriodic || fresh)
                            nm_hes_desktop_note(box->_dev,fresh?slow.words:nullptr,hsPeriodic?work.counts:nullptr);
                    }
                    reporting.clear(std::memory_order_release);
                });
'''+s[j:]
