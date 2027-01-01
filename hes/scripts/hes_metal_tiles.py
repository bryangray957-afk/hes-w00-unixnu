"""Apply the HES A840 per-tile resolve bounds to a private NativeMetal tree."""
from hes_baldur import ROOT, OBJC, replace
import shutil

STAMP = 'a840-scissor-v1'
SWITCH = 'HES_DISABLE_A840_TILE_BOUNDS'
UI_STAMP = 'a840-ws-fp16-v1'
UI_SWITCH = 'HES_DISABLE_A840_UI_PASSES'


def adapt(src):
    if not (src/'.hes-baldur-rev').is_file() or (src/'.git').exists():
        raise ValueError('expected staged HES renderer')
    folder = src/'cpp/pm4-a740/src'
    path = folder/'emitter.cpp'
    s = path.read_text()
    s = replace(s, '#include <vector>', '''#include <vector>
#include "HesTileBounds.h"''')
    anchor = '                    const bool preferGmem1x = limits.prefer_gmem_1x || envPreferGmemTiled1x;'
    s = replace(s, anchor, anchor + '''
                    static const bool hes_tiles_enabled = []() {
                        const char *off = std::getenv("''' + SWITCH + '''");
                        return !off || !off[0] || off[0] == '0';
                    }();
                    const bool hes_ui_color = hes_tiles_enabled && NM_PM4_IS_GEN8 &&
                        limits.chip_id == NM_ADRENO840_CHIP_ID && !pass_has_uav_writes &&
                        !resolve_mask && !sep_stencil_ptr && !oq_vis_va && cur_pass_oq.slots.empty();''')
    # This branch remains inside can_fallback_to_sysmem(), !preferGmem1x,
    # !raster_order_feedback and the single-sample check.
    anchor = '''                                        batch_a740_high_tile_demoted += 1ULL;
                                    }
                                    rp.render_mode = NM_RENDER_MODE_SYSMEM;'''
    s = replace(s, anchor, anchor + '''
                                } else if (hes_ui_color && HesTileBounds::direct(rp, plan, facts)) {
                                    ++hes_work[plan.total_tiles == 1 ? 2 : 3];
                                    rp.render_mode = NM_RENDER_MODE_SYSMEM;''')
    s = replace(s, '                        struct GmemScissorClip {', '''                        HesTileBounds hes_bounds;
                        struct GmemScissorClip {''')
    anchor = '                            uint32_t ux0 = rp.render_width, uy0 = rp.render_height, ux1 = 0u, uy1 = 0u;'
    s = replace(s, anchor, '''                            if (hes_ui_color && fused_spans.size() == 1)
                                hes_bounds.begin(rp, plan);
''' + anchor)
    anchor = '                                                ux0 = std::min(ux0, sx0);'
    s = replace(s, anchor, '''                                                hes_bounds.draw(sx0, sy0, sx1, sy1);
''' + anchor)
    s = replace(s, 'const NmA740GmemClipRect *tile_clip =', 'const NmA740GmemClipRect *pass_clip =')
    anchor = '                                    const bool prof_this_tile ='
    s = replace(s, anchor, '''                                    const auto *tile_clip =
                                        !gmem_pass_uses_cp_blit && !run_hw_vsc && !gmem_has_oq &&
                                        !gmem_any_uav_writes && !has_general_midpass_barrier
                                        ? hes_bounds.clip(pass_clip, tx, ty) : pass_clip;
                                    if (tile_clip != pass_clip) {
                                        ++hes_work[4];
                                        hes_work[5] += hes_bounds.saved(*pass_clip, *tile_clip,
                                            tx, ty, HesTileBounds::color_bytes(rp));
                                    }
''' + anchor)
    if (s.count('!has_body_fb_loads, tile_clip,') != 1 or
            s.count('tile_clip, run_hw_vsc, gmem_has_oq,') != 1):
        raise ValueError('A840 tile load/store interface has changed')
    # Like Baldur's ws-work probe, count only real encoder decisions. Never
    # scan IBs or insert GPU packets. Publish after writer.finish() succeeded.
    anchor = 'std::atomic<uint64_t> g_pm4_gmem_emitted{0};'
    s = replace(s, anchor, anchor + '''
std::atomic<uint64_t> g_hes_work[10]{};''')
    anchor = '    uint64_t batch_gmem_emitted = 0ULL;'
    s = replace(s, anchor, anchor + '''
    uint64_t hes_work[10]{};''')
    for name, index, fb in [('gmem', 6, 'is_fb_fetch_pass'),
                            ('sysmem', 7, '(facts.fb_mask || facts.fb_barriers)')]:
        anchor = 'batch_' + name + '_emitted += 1ULL;'
        indent = ' ' * (28 if name == 'gmem' else 20)
        s = replace(s, anchor, anchor + '\n' + indent +
                    f'if ({fb}) ++hes_work[{index}];\n' + indent +
                    'if (rp.color_count && rp.colors[0].pixel_format == NM_FMT_RGBA16_FLOAT &&\n' +
                    indent + '    uint64_t(rp.render_width) * rp.render_height >= 3000000ull)\n' +
                    indent + f'    ++hes_work[{index+2}];')
    anchor = '        if (batch_gmem_emitted > 0ULL) {'
    s = replace(s, anchor, '''        hes_work[0] = batch_gmem_emitted;
        hes_work[1] = batch_sysmem_emitted;
        for (unsigned i = 0; i < 10; ++i)
            if (hes_work[i]) g_hes_work[i].fetch_add(hes_work[i], std::memory_order_relaxed);
''' + anchor)
    s += '''
#if NM_PM4_IS_GEN8
extern "C" void hes_a840_work_take(uint16_t *counts) {
    for (unsigned i = 0; i < 10; ++i) {
        uint64_t v = nm::pm4::g_hes_work[i].exchange(0, std::memory_order_relaxed);
        if (i == 5) v >>= 20;
        counts[i] = uint16_t(v > 511 ? 511 : v);
    }
}
#endif
'''
    mm = src/OBJC
    t = mm.read_text()
    anchor = 'static void nm_hes_stage(io_service_t port, uint16_t stage) {'
    t = replace(t, anchor, 'extern "C" void hes_a840_work_take(uint16_t *);\n' + anchor)
    anchor = '        const uint32_t n = sPassEmitLogSubmits.fetch_add(1u, std::memory_order_relaxed) + 1u;'
    t = replace(t, anchor, anchor + '''
#if TARGET_OS_OSX && !defined(NM_V2_HOST_TEST)
        // No per-frame IPC. Use the existing progress channel and never
        // block another submitter on a diagnostic snapshot.
        if (!(n & 127u) && self->_acceleratorPort && nm_v2_is_window_server_proc()) {
            static std::atomic_flag reporting = ATOMIC_FLAG_INIT;
            if (!reporting.test_and_set(std::memory_order_acquire)) {
                uint16_t counts[10];
                hes_a840_work_take(counts);
                for (unsigned i = 0; i < 10; ++i)
                    nm_hes_stage(self->_acceleratorPort, uint16_t(0x5400 + (i << 9) + counts[i]));
                reporting.clear(std::memory_order_release);
            }
        }
#endif''')
    mm.write_text(t)
    shutil.copyfile(ROOT/'hes/gpu/HesTileBounds.h', folder/'HesTileBounds.h')
    path.write_text(s)


def ui_passes(src):
    """Extend the staged Baldur R168b WindowServer route, including 16F scanout."""
    if not (src/'.hes-baldur-rev').is_file() or (src/'.git').exists():
        raise ValueError('expected staged HES renderer')
    path = src/'cpp/pm4-a740/src/emitter.cpp'
    s = path.read_text()
    start = s.index('                        bool wsDirect = false;')
    end = s.index('                        if (wsDirect) {',start)
    w = s[start:end]
    for check in ('!raster_order_feedback', '!pass_has_uav_writes', '!facts.fb_barriers',
                  '!pass_body_has_sync_or_uav_write', '!pass_body_uses_multi_viewport',
                  'fused_spans.size() == 1u', 'can_fallback_to_sysmem(rp)',
                  'pack_fb_fetch_descriptors(rp, nullptr,', '&& n == 1u)'):
        if check not in w:
            raise ValueError('Baldur A840 FB-fetch guard changed: '+check)
    # Only switch on the existing WindowServer-only path. Keep the explicit
    # mask override and both opt-outs. The code above already checked A840.
    w = replace(w, 'static const int wsMask = []() {',
                'static const int wsMask = []() {\n' +
                '                            if (!isWsProc || !hes_tiles_enabled) return 0;\n' +
                '                            const char *off = std::getenv("' + UI_SWITCH + '");\n' +
                "                            if (off && off[0] && off[0] != '0') return 0;")
    w = replace(w, ' & 0x1f : 0;', ' & 0x1f : 0x1f;')
    w = replace(w, 'c.pixel_format == NM_FMT_RGBA8_UNORM) &&',
                'c.pixel_format == NM_FMT_RGBA8_UNORM ||\n' +
                '                                 c.pixel_format == NM_FMT_RGBA16_FLOAT) &&')
    # 16F occupies twice the color-cache space. Keep a smaller size limit
    # for multi-draw work. Never move a large multiple-feedback pass.
    w = replace(w, 'const bool lin = c.layout == NM_LAYOUT_LINEAR;', '''
                            const uint32_t cpp = c.pixel_format == NM_FMT_RGBA16_FLOAT ? 8u : 4u;
                            const bool compact = px && px <= 384u * 1024u / cpp &&
                                gmem_active_tiles == 1u;
                            const bool lin = c.layout == NM_LAYOUT_LINEAR &&
                                c.width >= rp.render_width && c.height >= rp.render_height &&
                                c.stride_bytes >= uint64_t(rp.render_width) * cpp &&
                                c.size_bytes >= uint64_t(c.stride_bytes) * (rp.render_height - 1u) +
                                                uint64_t(rp.render_width) * cpp;''')
    w = replace(w, '&& ls && lin && tiny &&',
                '&& ls && lin && tiny &&\n' +
                '                                       (cpp == 4u || compact) &&')
    w = replace(w, 'facts.draws == 1u && !fb_fetch_gmem_unsupported &&',
                '(facts.draws == 1u || (compact && facts.draws >= 2u && facts.draws <= 6u)) &&\n' +
                '                                !fb_fetch_gmem_unsupported &&')
    # Keep the existing descriptor probe. A failed packing attempt must
    # preserve the original GMEM pass, and never set the counter.
    w = replace(w, '&& n == 1u)\n                                    fb_fetch_pre_vsc_demote = true;',
                '''&& n == 1u) {
                                    fb_fetch_pre_vsc_demote = true;
                                    ++hes_work[3];
                                }''')
    w = replace(w, '                            const bool ub =',
                '                            if (wsDirect) ++hes_work[2];\n' +
                '                            const bool ub =')
    s = s[:start]+w+s[end:]
    # WK19 counts non-feedback and feedback routing separately. Retain
    # exact counts through 255. Above that, encode conservative groups
    # of eight because several real WS batches exceeded 511 passes.
    s = replace(s, '++hes_work[plan.total_tiles == 1 ? 2 : 3];', '++hes_work[2];')
    s = replace(s, 'counts[i] = uint16_t(v > 511 ? 511 : v);',
                '''if (v >= 256) v = 256 + ((v - 256) >> 3);
        counts[i] = uint16_t(v > 511 ? 511 : v);''')
    path.write_text(s)


SLICE_STAMP = 'a840-ws-gmem-slice-v1'
SLICE_SWITCH = 'HES_DISABLE_A840_SLICE_FENCE'


def slice_fence(src):
    """WindowServer GMEM feedback only. External fences and SYSMEM are unchanged."""
    if not (src/'.hes-baldur-rev').is_file() or (src/'.git').exists():
        raise ValueError('expected staged HES renderer')
    pm = src/'cpp/pm4-a740'
    path = pm/'include/pm4_a740/ib_writer.hpp'
    anchor = '    NmEmitStatus emit_a740_gmem_fb_fetch_barrier();'
    h = replace(path.read_text(), anchor, anchor + '''
    bool hes_slice_allowed = false;
    uint32_t hes_slice_count = 0;
    bool hes_use_slice() const {
        return hes_slice_allowed && chip_id() == NM_ADRENO840_CHIP_ID &&
               !pass_has_uav_writes_ && !has_dirty_uche() &&
               !(dirty_domains_ & NM_DIRTY_CP_MEM_WRITE);
    }
    NmEmitStatus hes_emit_slice_fence();''')
    path.write_text(h)
    path = pm/'src/ib_writer.cpp'
    anchor = 'NmEmitStatus IbWriter::emit_a740_gmem_fb_fetch_barrier() {'
    impl = (ROOT/'hes/gpu/HesSliceFence.inc').read_text()
    w = replace(path.read_text(), anchor, impl + '\n' + anchor)
    anchor = '    if (is_a750() && !has_dirty_uche() && !sSplitAllBarriersFb) {'
    w = replace(w, anchor, '''    if (hes_use_slice() && !sSplitAllBarriersFb && !sNoSubpassFence)
        return hes_emit_slice_fence();
''' + anchor)
    path.write_text(w)
    path = pm/'src/gmem_a740.cpp'
    anchor = '        if (writer.is_a750() && !writer.has_dirty_uche() && !sNoSubpassFenceTile) {'
    g = replace(path.read_text(), anchor, '''        if (writer.hes_use_slice() && !sNoSubpassFenceTile) {
            st = writer.hes_emit_slice_fence();
            if (st != NM_EMIT_OK) return st;
        } else ''' + anchor.lstrip())
    path.write_text(g)
    path = pm/'src/emitter.cpp'
    s = path.read_text()
    if UI_SWITCH not in s:
        raise ValueError('slice overlay requires HES UI passes')
    # Suppress speculation for general barriers, UAVs, queries, MSAA,
    # indirect and raster-ordered passes. Initial body scratch encodes
    # commands before the GMEM-vs-SYSMEM decision. Only account for a
    # recording when GMEM actually emits the replay.
    anchor = '                        const uint32_t initial_draw_count = facts.draws;'
    s = replace(s, anchor, anchor + '''
                        static const bool hes_slice_enabled = [](){
#if defined(__APPLE__) && NM_PM4_IS_GEN8
                            const char *p = ::getprogname();
                            if (!p || std::strcmp(p, "WindowServer")) return false;
                            for (auto key : {"''' + SLICE_SWITCH + '''", "HES_DISABLE_A840_UI_PASSES",
                                             "NATIVE_METAL_SPLIT_ALL_BARRIERS", "NM_A750_NO_SUBPASS_FENCE"}) {
                                const char *v = std::getenv(key);
                                if (v && v[0] && v[0] != '0') return false;
                            }
                            return true;
#else
                            return false;
#endif
                        }();
                        const bool hes_slice = hes_slice_enabled && hes_ui_color &&
                            !raster_order_feedback && !rp.has_depth_stencil && rp.reserved <= 1u &&
                            rp.color_count == 1u && rp.sample_count <= 1u &&
                            facts.fb_mask == 1u && !facts.general_barrier && !facts.indirect &&
                            facts.draws && rp.colors[0].load_action == NM_LOAD_ACTION_LOAD &&
                            rp.colors[0].store_action == NM_STORE_ACTION_STORE &&
                            (rp.colors[0].pixel_format == NM_FMT_RGBA16_FLOAT ||
                             rp.colors[0].pixel_format == NM_FMT_BGRA8_UNORM ||
                             rp.colors[0].pixel_format == NM_FMT_RGBA8_UNORM);
                        unsigned hes_recorded = 0;
''')
    anchor = '                            body_scratch.clear_dirty_domains();'
    s = replace(s, anchor, anchor + '\n                            body_scratch.hes_slice_allowed = hes_slice;')
    anchor = '                            rst = body_scratch.finish(tls_gmem_body_batch);'
    s = replace(s, anchor, '                            hes_recorded = body_scratch.hes_slice_count;\n' + anchor)
    anchor = '                                    st = emit_gmem_tile_begin(writer, rp, plan, tx, ty,'
    s = replace(s, anchor, '''                                    writer.hes_slice_allowed = hes_slice && !gmem_any_uav_writes &&
                                        fused_spans.size() == 1u && !gmem_has_oq && !run_hw_vsc &&
                                        !gmem_pass_uses_cp_blit;
                                    const unsigned hes_before = writer.hes_slice_count;
''' + anchor)
    i = s.index(anchor)
    j = s.index('                                    is_first_tile = false;', i)
    s = s[:j] + '''                                    writer.hes_slice_allowed = false;
                                    hes_work[4] += writer.hes_slice_count - hes_before;
''' + s[j:]
    anchor = 'if (is_fb_fetch_pass) ++hes_work[6];'
    s = replace(s, anchor, anchor + '\n                            hes_work[5] += hes_recorded;')
    # WK20 reuses two v19 counters which have remained zero on the tablet.
    # The per-tile clipping decision and the other eight fields stay intact.
    i = s.index('                                    if (tile_clip != pass_clip) {')
    j = s.index('                                    const bool prof_this_tile =', i)
    if 'hes_bounds.saved(' not in s[i:j] or j-i>470:
        raise ValueError('A840 clip accounting changed')
    s = s[:i]+s[j:]
    s = replace(s, '        if (i == 5) v >>= 20;\n', '')
    path.write_text(s)


CHAIN_SWITCH = 'HES_DISABLE_A840_PASS_CHAIN'
CHAIN_STAMP = 'a840-ws-ccu-chain-v1'


def pass_chain(src):
    """Keep the A840 GMEM layout across adjacent, independently synchronized UI passes."""
    if not (src/'.hes-baldur-rev').is_file() or (src/'.git').exists():
        raise ValueError('expected staged HES renderer')
    path = src/'cpp/pm4-a740/src/emitter.cpp'
    s = path.read_text()
    for anchor in ('if (gmem_ccu_active && cmd.opcode != NM_CMD_BEGIN_PASS)',
                   'emit_gmem_pass_preamble(writer, rp, plan, gmem_fb_order, gmem_ccu_active,',
                   'writer.ensure_budget(NM_PM4_IS_GEN8 ? 160 : 120, 0, 0,',
                   'Entering SYSMEM render pass: ensure CCU is restored',
                   'hes_work[5] += hes_recorded;'):
        if s.count(anchor) != 1:
            raise ValueError('unexpected A840 CCU contract: '+anchor)
    close = s.rfind('\n    st = ensure_sysmem_ccu_mode();')
    if close < 0 or not 0 < s.index('    st = writer.finish(out);') - close < 500:
        raise ValueError('missing end-of-batch restore')
    anchor = '                        bool wsDirect = false;'
    s = replace(s, anchor, '''                        static const bool hes_chain_on = [](){
                            const char *off = std::getenv("''' + CHAIN_SWITCH + '''");
                            return !off || !*off || *off == '0';
                        }();
                        // No query, binning, fusion, explicit fence, CP resolve, or
                        // shader write may cross this single-color layout shortcut.
                        const bool hes_chain_ok = hes_slice_enabled && hes_chain_on && hes_ui_color &&
                            !prof_is_armed() && !raster_order_feedback && fused_spans.size() == 1u &&
                            !use_hw_vsc && !gmem_lrz_eligible && !facts.indirect && facts.draws &&
                            !facts.general_barrier && !gmem_hoisted_wait_fence && !gmem_hoisted_signal_fence &&
                            HesTileBounds::color_bytes(rp) != 0u &&
                            !nm_a740_gmem_color_store_uses_cp_blit(&rp.colors[0], rp.sample_count,
                                                                  rp.render_width, rp.render_height);
''' + anchor)
    # Validate the next pass against the real segment budget after the IB2
    # plan and all BO/relocation counts are known. Never delay across a split.
    anchor = '''                            if (gmem_ccu_active &&
                                writer.would_exceed_current_segment(req_ib1, count_unseen_gmem_bos(),
                                                                    total_pass_relocs, req_ib2)) {'''
    s = replace(s, anchor, '''                            if (gmem_ccu_active && (!hes_chain_ok ||
                                writer.would_exceed_current_segment(req_ib1, count_unseen_gmem_bos(),
                                                                    total_pass_relocs, req_ib2))) {''')
    anchor = '                            st = writer.begin_pass(pass_id, cur_unsplittable);'
    s = replace(s, anchor, '''                            if (gmem_ccu_active) ++hes_work[5];
''' + anchor)
    i = s.index('                            // Always emit full GMEM pass epilogue')
    j = s.index('                            if (gmem_has_oq) {', i)
    if 'st = emit_gmem_pass_epilogue(writer);' not in s[i:j] or j-i>700:
        raise ValueError('unexpected GMEM pass close')
    s = s[:i] + '''                            // Keep the full GmemPass clean/wait/invalidate. Reserve
                            // the inter-pass sync plus the complete restore in this IB1,
                            // even if the candidate is empty or demotes to SYSMEM.
                            const bool hes_pending = hes_chain_ok && !gmem_any_uav_writes &&
                                !gmem_pass_uses_cp_blit && !run_hw_vsc && !gmem_has_oq &&
                                cur_end_ci < hdr.command_count - 1u &&
                                commands[cur_end_ci + 1u].opcode == NM_CMD_BEGIN_PASS &&
                                !writer.would_exceed_current_segment(320u, 0u, 0u);
                            st = hes_pending ? emit_gmem_inter_pass_sync(writer)
                                             : emit_gmem_pass_epilogue(writer);
                            if (st != NM_EMIT_OK) return st;
                            if (hes_pending && writer.would_exceed_current_segment(160u, 0u, 0u))
                                return NM_EMIT_ERR_OUT_OF_CAPACITY;
''' + s[j:]
    s = replace(s, '                            gmem_ccu_active = false;',
                   '                            gmem_ccu_active = hes_pending;')
    # WK21 counts accepted adjacent pairs. The pre-recorded IB2 site
    # count is no longer needed. Keep actual tile fence counts in slot 4.
    for line in ('                        unsigned hes_recorded = 0;',
                 '                            hes_recorded = body_scratch.hes_slice_count;',
                 '                            hes_work[5] += hes_recorded;'):
        s = replace(s, line+'\n', '')
    path.write_text(s)


WIDE_SWITCH = 'HES_DISABLE_A840_WIDE_PASSES'
WIDE_STAMP = 'a840-ws-wide-fp16-v1'
TURNIP_SWITCH = 'HES_DISABLE_A840_TURNIP_PASSES'
TURNIP_STAMP = 'a840-ylp-e5a5983-pass-v1'


def wide_passes(src):
    """Extend Baldur's WS-only route to backed FP16 and preserve ordered dependencies."""
    if not (src/'.hes-baldur-rev').is_file() or (src/'.git').exists():
        raise ValueError('expected staged HES renderer')
    path = src/'cpp/pm4-a740/src/emitter.cpp'
    s = path.read_text()
    if CHAIN_SWITCH not in s:
        raise ValueError('missing A840 pass chain')
    anchor = '                        static const bool hes_chain_on = [](){'
    s = replace(s, anchor, '''                        static const bool hes_wide = [](){
                            const char *off = std::getenv("''' + WIDE_SWITCH + '''");
                            return !off || !*off || *off == '0';
                        }();
''' + anchor)
    # NativeMetal only hoists addressless Metal fences at the boundary.
    # A signal has no PM4 side effects. Keep the actual wait, including
    # the full inter-pass clean and invalidate, even with the same layout.
    for expected in ('NM_CMD_WAIT_FENCE && commands[j].inline_args[0] == 0ULL',
                     'NM_CMD_SIGNAL_FENCE && commands[j].inline_args[0] == 0ULL',
                     'st = writer.emit_a740_barrier(true, true, !gmem_ccu_active);',
                     'st = hes_pending ? emit_gmem_inter_pass_sync(writer)'):
        if expected not in s:
            raise ValueError('A840 fence semantics changed')
    s = replace(s, '!facts.general_barrier && !gmem_hoisted_wait_fence && !gmem_hoisted_signal_fence &&',
                '''!facts.general_barrier &&
                            ((!gmem_hoisted_wait_fence && !gmem_hoisted_signal_fence) ||
                             (hes_wide && !pass_body_unsafe_for_multitile_gmem(ci, cur_end_ci))) &&''')
    anchor = '#endif\n                        if (wsDirect) {'
    overlay = (ROOT/'hes/gpu/HesWidePass.inc').read_text()
    s = replace(s, anchor, '\n'.join(' '*24 + line if line else '' for line in overlay.splitlines())+'\n'+anchor)
    # WK22 dedicates the former SYSMEM detail fields to large FP16
    # feedback and to successful new routes, including sparse damage.
    i = s.index('                    if ((facts.fb_mask || facts.fb_barriers)) ++hes_work[7];')
    j = s.index('++hes_work[9];', i)+len('++hes_work[9];')
    if j-i > 390 or 'NM_FMT_RGBA16_FLOAT' not in s[i:j]:
        raise ValueError('unexpected SYSMEM counters')
    s = s[:i]+s[j:]
    s = replace(s, '                                ++hes_work[8];',
                '''                            {
                                ++hes_work[8];
                                if (is_fb_fetch_pass) ++hes_work[7];
                            }''')
    path.write_text(s)



def turnip_passes(src):
    """YLP e5a5983 desktop policy on HES's NativeMetal A840 emitter."""
    if not (src/'.hes-baldur-rev').is_file() or (src/'.git').exists():
        raise ValueError('expected staged HES renderer')
    pm = src/'cpp/pm4-a740/src'
    path = pm/'emitter.cpp'
    s = path.read_text()
    if WIDE_SWITCH not in s:
        raise ValueError('missing A840 wide pass policy')
    shutil.copyfile(ROOT/'hes/gpu/HesTurnipPass.h', pm/'HesTurnipPass.h')
    s = replace(s, '#include "HesTileBounds.h"', '#include "HesTileBounds.h"\n#include "HesTurnipPass.h"')

    # 0006: identify only overlap dependencies generated by the draw
    # bundle. The regular explicit Metal barrier paths never set hint 3.
    ffi = src/'rust/native-metal-v2-ffi/src/lib.rs'
    rust = ffi.read_text()
    anchor = 'if (f & NM_V2_DRAW_BUNDLE_FB_FETCH_BARRIER) != 0 {\n                p.explicit_barrier_ex(true, true, true);'
    rust = replace(rust, anchor, anchor.replace('explicit_barrier_ex(true, true, true)',
                                                'explicit_barrier_scoped_hint(true, true, true, 3)'))
    ffi.write_text(rust)
    planner = src/'rust/metal-plan/src/batch_builder.rs'
    rust = planner.read_text()
    anchor = '                        [u64::from(fb_fetch_only), 0, 0, 0, 0]'
    rust = replace(rust, anchor, '''                        let generated = fb_fetch_only && cs_scope_hint == 3 && cur_pass_id != 0;
                        [u64::from(fb_fetch_only), 0, 0, 0, if generated { 0x48455301 } else { 0 }]''')
    planner.write_text(rust)

    # Piggyback on NativeMetal's existing pass scan. A malformed, fused
    # or unrecognized stream may not establish attachment liveness.
    s = replace(s, '    struct PassFacts {', '    struct PassFacts {\n        HesTurnipPass ylp{};')
    s = replace(s, 'uint32_t limit, bool fused) -> PassFacts {',
                'uint32_t limit, bool fused, unsigned colors = 0) -> PassFacts {')
    s = replace(s, '                    f.fb_mask |= mask;', '''                    f.fb_mask |= mask;
                    if (colors) f.ylp.pipeline(batch_bytes + hdr.payload_offset + c.payload_offset,
                                                c.payload_bytes, mask, colors > 1u);''')
    s = replace(s, '                    if (pipe_fb && !f.fb_barriers) f.fb_before_barrier = true;',
                '''                    if (colors) f.ylp.draw();
                    if (pipe_fb && !f.fb_barriers) f.fb_before_barrier = true;''')
    s = replace(s, '                    if (c.inline_args[0] == 1 && !c.inline_args[1]) ++f.fb_barriers;',
                '''                    if (colors) f.ylp.edge(c);
                    if (c.inline_args[0] == 1 && !c.inline_args[1]) ++f.fb_barriers;''')
    s = replace(s, '                case NM_CMD_WRITE_TIMESTAMP: break;\n                default: continue;',
                '''                case NM_CMD_WRITE_TIMESTAMP: f.ylp.trusted = false; break;
                case NM_CMD_NOP: case NM_CMD_SET_VERTEX_BUFFERS: case NM_CMD_SET_DEPTH_STENCIL_STATE:
                case NM_CMD_SET_DEPTH_BIAS: case NM_CMD_SET_BLEND_COLOR: case NM_CMD_SET_GRAPHICS_CONSTANTS:
                case NM_CMD_SET_GRAPHICS_BINDLESS: case NM_CMD_SET_SHADER_UBO: case NM_CMD_SET_FS_PREFETCH:
                    continue;
                case NM_CMD_WAIT_FENCE: case NM_CMD_SIGNAL_FENCE:
                    if (c.inline_args[0]) f.ylp.trusted = false;
                    continue;
                default: f.ylp.trusted = false; continue;''')
    anchor = '                    const PassFacts facts = inspect_pass(ci, hdr.command_count, false);'
    s = replace(s, anchor, '''                    static const bool hes_turnip_on = [](){
#if defined(__APPLE__) && NM_PM4_IS_GEN8
                        const char *p = ::getprogname();
                        if (!p || std::strcmp(p, "WindowServer")) return false;
                        for (auto key : {"''' + TURNIP_SWITCH + '''", "HES_DISABLE_A840_UI_PASSES",
                                         "HES_DISABLE_A840_WIDE_PASSES"}) {
                            const char *v = std::getenv(key);
                            if (v && v[0] && v[0] != '0') return false;
                        }
                        return std::getenv("BALDUR_WS_ROUTE") == nullptr;
#else
                        return false;
#endif
                    }();
                    const bool hes_turnip = hes_turnip_on && hes_ui_color && !raster_order_feedback &&
                        !rp.has_depth_stencil && rp.sample_count <= 1u && rp.reserved <= 1u &&
                        rp.color_count && rp.render_mode == NM_RENDER_MODE_GMEM && !prof_is_armed();
                    const PassFacts facts = inspect_pass(ci, hdr.command_count, false,
                                                         hes_turnip ? rp.color_count : 0u);
                    const bool hes_eligible = hes_turnip && facts.ylp.trusted && !facts.indirect &&
                        !facts.general_barrier && facts.has_pipe_bind && facts.draws;
                    bool hes_trimmed = false;''')
    # Validate the original descriptor before replanning. Restrict
    # trimming to the current pass and never let it hide a fused use.
    anchor = '                        if (gmem_end_ci == hdr.command_count) return NM_EMIT_ERR_UNSPLITTABLE_PASS;'
    s = replace(s, anchor, anchor + '''
                        if (hes_eligible && rp.color_count > 1u) {
                            const uint32_t keep = facts.ylp.kept(rp);
                            if (keep < rp.color_count) {
                                auto smaller = rp;
                                smaller.color_count = keep;
                                NmA740GmemTilePlan reduced{};
                                if (nm_a740_plan_gmem_tiles_mrt_for_chip_ex(limits.chip_id, &smaller,
                                    resolve_colors, 0, nullptr, &reduced) == NM_EMIT_OK) {
                                    hes_work[10] += rp.color_count - keep;
                                    rp = smaller;
                                    plan = reduced;
                                    hes_trimmed = true;
                                }
                            }
                        }''')

    # The GMEM tile entry remains the dependency for the first draw.
    # Consecutive fetches on the same RT then run in hardware raster
    # order. A plain draw, explicit barrier or a fusion boundary excludes
    # this path. Never elide an explicit barrier, nor a SYSMEM flush.
    s = replace(s, '        bool pass_raster_order_feedback = false;',
                '        bool pass_raster_order_feedback = false;\n        bool hes_ordered_body = false;')
    anchor = '                        const bool hes_slice = hes_slice_enabled && hes_ui_color &&'
    if anchor not in s: raise ValueError('missing slice fence guard')
    anchor = '                            gmem_pstate.color_count = rp.color_count;'
    s = replace(s, anchor, anchor + '\n                            gmem_pstate.hes_ordered_body = hes_ordered;')
    anchor = '                            rp.colors[0].pixel_format == NM_FMT_RGBA8_UNORM);'
    s = replace(s, anchor, anchor + '''
                        const bool hes_ordered = hes_eligible && hes_slice && facts.ylp.allFetch &&
                            facts.fb_before_barrier && facts.ylp.autoEdges &&
                            facts.fb_barriers == facts.ylp.autoEdges &&
                            facts.ylp.autoEdges < facts.draws &&
                            rp.colors[0].pixel_format == NM_FMT_RGBA16_FLOAT &&
                            rp.colors[0].layout == NM_LAYOUT_LINEAR;''')
    s = replace(s, '                    return dst_writer.emit_a740_gmem_fb_fetch_barrier();',
                '''                    if (pstate.hes_ordered_body && c.inline_args[4] == HesTurnipPass::autoFetch &&
                        dst_writer.hes_use_slice()) return NM_EMIT_OK;
                    return dst_writer.emit_a740_gmem_fb_fetch_barrier();''')
    s = replace(s, 'if (cur_end_ci + 1u < hdr.command_count &&',
                'if (!hes_trimmed && !hes_ordered && cur_end_ci + 1u < hdr.command_count &&')
    s = replace(s, 'const bool gmem_fb_order = raster_order_feedback;',
                'const bool gmem_fb_order = raster_order_feedback || hes_ordered;')
    s = replace(s, 'const bool defer_fb_tile_begin_sync =\n',
                'const bool defer_fb_tile_begin_sync = !hes_ordered &&\n')

    # 0008: skip gaps inside the global render-area envelope only where
    # an exact per-tile intersection was computed for every draw.
    bounds = pm/'HesTileBounds.h'
    h = bounds.read_text()
    h = replace(h, '    const Rect *clip(', '''    bool untouched(uint32_t x, uint32_t y) const {
        return count && x < columns && y < count / columns && !tiles[y * columns + x].touched.x1;
    }

    const Rect *clip(''')
    bounds.write_text(h)
    anchor = '                                    const bool prof_this_tile ='
    s = replace(s, anchor, '''                                    if (hes_eligible && pass_clip && !run_hw_vsc &&
                                        !gmem_pass_uses_cp_blit && !gmem_has_oq && !gmem_any_uav_writes &&
                                        !has_general_midpass_barrier && fused_spans.size() == 1u &&
                                        hes_bounds.untouched(tx, ty)) {
                                        ++hes_work[11];
                                        continue;
                                    }
                                    if (hes_ordered) hes_work[12] += facts.ylp.autoEdges;
''' + anchor)

    # Preserve the original ten counters for the PM4 checker. The guest
    # reuses the same ten existing USB slots, without extra IPC.
    for name in ('g_hes_work', 'hes_work'):
        s = replace(s, ' ' + name + '[10]{};', ' ' + name + '[13]{};')
    s = replace(s, 'i < 10; ++i)\n            if (hes_work[i])',
                'i < 13; ++i)\n            if (hes_work[i])')
    s += '''
#if NM_PM4_IS_GEN8
extern "C" void hes_a840_turnip_take(uint16_t *counts) {
    for (unsigned i = 0; i < 3; ++i) {
        uint64_t v = nm::pm4::g_hes_work[10 + i].exchange(0, std::memory_order_relaxed);
        if (v >= 256) v = 256 + ((v - 256) >> 3);
        counts[i] = uint16_t(v > 511 ? 511 : v);
    }
}
#endif
'''
    path.write_text(s)
    mm = src/OBJC
    t = replace(mm.read_text(), 'extern "C" void hes_a840_work_take(uint16_t *);',
                'extern "C" void hes_a840_work_take(uint16_t *);\nextern "C" void hes_a840_turnip_take(uint16_t *);')
    t = replace(t, '                hes_a840_work_take(counts);', '''                hes_a840_work_take(counts);
                uint16_t ylp[3];
                hes_a840_turnip_take(ylp);
                counts[2] = ylp[0]; counts[5] = ylp[1]; counts[9] = ylp[2];''')
    mm.write_text(t)


COST_SWITCH = 'HES_DISABLE_A840_PASS_COST'
COST_STAMP = 'a840-ws-scissor-cost-v1'


def pass_cost(src):
    """Apply the short-pass bandwidth decision before recording the GMEM body."""
    if not (src/'.hes-baldur-rev').is_file() or (src/'.git').exists():
        raise ValueError('expected staged HES renderer')
    pm = src/'cpp/pm4-a740/src'
    path = pm/'emitter.cpp'
    s = path.read_text()
    if TURNIP_SWITCH not in s:
        raise ValueError('missing A840 YLP pass policy')
    shutil.copyfile(ROOT/'hes/gpu/HesPassCost.h',pm/'HesPassCost.h')
    s = replace(s, '#include "HesTurnipPass.h"', '#include "HesTurnipPass.h"\n#include "HesPassCost.h"')
    s = replace(s, '        HesTurnipPass ylp{};', '        HesTurnipPass ylp{};\n        HesPassCost cost{};')
    s = replace(s, 'bool fused, unsigned colors = 0) -> PassFacts {',
                'bool fused, unsigned colors = 0, const NmRenderPassBeginPayload *cost = nullptr) -> PassFacts {')
    s = replace(s, '                case NM_CMD_SET_VIEWPORT_SCISSOR: f.scissor = true; continue;',
                '''                case NM_CMD_SET_VIEWPORT_SCISSOR:
                    if (cost) f.cost.set(batch_bytes+hdr.payload_offset+c.payload_offset,c.payload_bytes);
                    f.scissor=true;continue;''')
    s = replace(s, '                    if (colors) f.ylp.draw();',
                '''                    if (colors) f.ylp.draw();
                    if (cost && f.draws<8u) f.cost.draw(cost->render_width,cost->render_height);''')
    anchor = '                    const PassFacts facts = inspect_pass(ci, hdr.command_count, false,'
    s = replace(s, anchor, '''                    static const bool hes_cost_on = [](){
                        const char *off = std::getenv("''' + COST_SWITCH + '''");
                        return !off || !off[0] || *off=='0';
                    }();
                    const bool hes_estimate = hes_cost_on && hes_turnip && !preferGmem1x &&
                        rp.color_count==1u && !commands[ci].inline_args[3];
''' + anchor)
    s = replace(s, 'hes_turnip ? rp.color_count : 0u);',
                'hes_turnip ? rp.color_count : 0u, hes_estimate ? &rp : nullptr);')

    # All original GMEM and attachment validation runs first. Early SYSMEM
    # goes through the normal pass emitter, including pre-read flushing,
    # inter-pass coherency, explicit fences, and the original error path.
    # Reuse the verified descriptor in this same pass. A failed probe never
    # leaves a partially populated descriptor for a later fallback.
    desc = '''                    std::vector<uint32_t> sys_fb_desc_words;
                    uint32_t sys_fb_tex_count = 0u;'''
    s = replace(s,desc+'\n','')
    s = replace(s, '                            if (!pack_fb_fetch_descriptors(rp, nullptr, sys_fb_mask,',
                '                            if (!hes_prepacked && !pack_fb_fetch_descriptors(rp, nullptr, sys_fb_mask,')
    anchor = '''                    if (rp.render_mode == NM_RENDER_MODE_GMEM) {
                        writer.reset_sysmem_mrt_dirty_mask();'''
    s = replace(s, anchor, desc+'''
                    bool hes_prepacked=false;
                    if (hes_estimate && hes_eligible && facts.draws<=8u &&
                        !facts.fb_barriers && !hes_trimmed &&
                        (!facts.fb_mask || (facts.fb_mask==1u && facts.fb_before_barrier)) &&
                        facts.cost.direct(rp) && can_fallback_to_sysmem(rp)) {
                        bool valid=true;
                        if (facts.fb_mask) {
                            const char *saved=g_pm4_last_tag;
                            valid=pack_fb_fetch_descriptors(rp,nullptr,1u,sys_fb_desc_words,sys_fb_tex_count)
                                && sys_fb_tex_count==1u;
                            hes_prepacked=valid;
                            if (!valid) { sys_fb_desc_words.clear();sys_fb_tex_count=0; }
                            g_pm4_last_tag=saved;
                        }
                        if (valid) {
                            rp.render_mode=NM_RENDER_MODE_SYSMEM;
                            ++hes_work[facts.fb_mask?3:2];
                            ++hes_work[facts.fb_mask?14:13];
                        }
                    }
''' + anchor)

    # RenderPass::onlyLoads also admits a discarded initial colour. Never
    # crop a stored clear, resolve, depth buffer, or unvalidated pass.
    anchor = '                                if (store_act != NM_STORE_ACTION_DONT_CARE && !loads) return false;'
    s = replace(s,anchor,'''                                if (store_act != NM_STORE_ACTION_DONT_CARE && !loads &&
                                    !(hes_estimate && hes_eligible && fused_spans.size()==1u &&
                                      load_act==NM_LOAD_ACTION_DONT_CARE && store_act==NM_STORE_ACTION_STORE &&
                                      att.layout==NM_LAYOUT_LINEAR && HesTileBounds::color_bytes(rp))) return false;''')
    anchor = '                            if (is_fb_fetch_pass) ++hes_work[6];'
    s = replace(s,anchor,anchor+'''
                            if (hes_estimate && hes_eligible && scissor_clip.active &&
                                rp.colors[0].load_action==NM_LOAD_ACTION_DONT_CARE &&
                                (scissor_clip.rect.x0 || scissor_clip.rect.y0 ||
                                 scissor_clip.rect.x1<rp.render_width || scissor_clip.rect.y1<rp.render_height))
                                ++hes_work[15];''')
    anchor = '                                if (is_fb_fetch_pass) ++hes_work[7];'
    s = replace(s,anchor,'''                                if (is_fb_fetch_pass) {
                                    ++hes_work[7];
                                    if (pass_draw_count==1u) ++hes_work[16];
                                    if (rp.colors[0].layout!=NM_LAYOUT_LINEAR) ++hes_work[17];
                                    if (fb_fetch_barrier_count) ++hes_work[18];
                                }''')
    for name in ('g_hes_work','hes_work'):
        s=replace(s,' '+name+'[13]{};', ' '+name+'[19]{};')
    s=replace(s,'i < 13; ++i)\n            if (hes_work[i])',
              'i < 19; ++i)\n            if (hes_work[i])')
    s+='''
#if NM_PM4_IS_GEN8
extern "C" void hes_a840_cost_take(uint16_t *counts) {
    for (unsigned i=0;i<6u;++i) {
        uint64_t v=nm::pm4::g_hes_work[13+i].exchange(0,std::memory_order_relaxed);
        if (v>=256) v=256+((v-256)>>3);
        counts[i]=uint16_t(v>511?511:v);
    }
}
#endif
'''
    path.write_text(s)
    mm=src/OBJC
    t=replace(mm.read_text(),'extern "C" void hes_a840_turnip_take(uint16_t *);',
              'extern "C" void hes_a840_cost_take(uint16_t *);')
    t=replace(t,'''                uint16_t ylp[3];
                hes_a840_turnip_take(ylp);
                counts[2] = ylp[0]; counts[5] = ylp[1]; counts[9] = ylp[2];''',
              '''                uint16_t cost[6];
                hes_a840_cost_take(cost);
                for (unsigned i=0;i<5;++i) counts[2+i]=cost[i];
                counts[9]=cost[5];''')
    mm.write_text(t)


ORDER_SWITCH = 'HES_DISABLE_A840_TILE_ORDER'
ORDER_STAMP = 'a840-ws-tiled-fetch-v1'


def tile_order(src):
    """Use YLP's ordered draw runs on backed A840 FP16 tile attachments."""
    if not (src/'.hes-baldur-rev').is_file() or (src/'.git').exists():
        raise ValueError('expected staged HES renderer')
    pm = src/'cpp/pm4-a740/src'
    path = pm/'emitter.cpp'
    s = path.read_text()
    if COST_SWITCH not in s:
        raise ValueError('missing A840 pass cost policy')
    shutil.copyfile(ROOT/'hes/gpu/HesTiledPass.h',pm/'HesTiledPass.h')
    s = replace(s, '#include "HesPassCost.h"', '#include "HesPassCost.h"\n#include "HesTiledPass.h"')
    s = replace(s, '        HesPassCost cost{};', '        HesPassCost cost{};\n        HesTiledPass tiled{};')
    s = replace(s, 'if (colors) f.ylp.draw();',
                'if (colors) { f.ylp.draw(); f.tiled.draw(f.ylp.reads); }')
    s = replace(s, 'if (colors) f.ylp.edge(c);',
                'if (colors) { f.ylp.edge(c); f.tiled.edge(); }')
    anchor = '                        const bool hes_ordered = hes_eligible && hes_slice && facts.ylp.allFetch &&'
    s = replace(s, anchor, '''                        static const bool hes_tile_order_on = [](){
                            const char *off=std::getenv("''' + ORDER_SWITCH + '''");
                            return !off || !*off || *off=='0';
                        }();
                        const bool hes_tiled = hes_tile_order_on && hes_cost_on && hes_eligible &&
                            !hes_trimmed && HesTiledPass::backed(rp);
                        const bool hes_tiled_order = hes_tiled && hes_slice && facts.tiled.ordered(facts);
                        const bool hes_ordered = hes_tiled_order || (hes_eligible && hes_slice && facts.ylp.allFetch &&''')
    s = replace(s, '''                            facts.ylp.autoEdges < facts.draws &&
                            rp.colors[0].pixel_format == NM_FMT_RGBA16_FLOAT &&
                            rp.colors[0].layout == NM_LAYOUT_LINEAR;''',
                '''                            facts.ylp.autoEdges < facts.draws &&
                            rp.colors[0].pixel_format == NM_FMT_RGBA16_FLOAT &&
                            rp.colors[0].layout == NM_LAYOUT_LINEAR);''')

    # The first ordinary draw has not been ordered with the reader. Keep
    # the transition fence even when the subsequent run can be ordered.
    s = replace(s, 'bool hes_ordered_body = false;', '''bool hes_ordered_body = false;
        bool hes_enter_reader = false;
        uint32_t hes_saved_edges = 0;''')
    s = replace(s, 'gmem_pstate.hes_ordered_body = hes_ordered;',
                '''gmem_pstate.hes_ordered_body = hes_ordered;
                            gmem_pstate.hes_enter_reader = hes_tiled_order && facts.tiled.prefix;''')
    s = replace(s, '''                    if (pstate.hes_ordered_body && c.inline_args[4] == HesTurnipPass::autoFetch &&
                        dst_writer.hes_use_slice()) return NM_EMIT_OK;''',
                '''                    if (pstate.hes_ordered_body && c.inline_args[4] == HesTurnipPass::autoFetch) {
                        if (pstate.hes_enter_reader) pstate.hes_enter_reader=false;
                        else if (dst_writer.hes_use_slice()) {
                            ++pstate.hes_saved_edges;
                            return NM_EMIT_OK;
                        }
                    }''')
    s = replace(s, 'if (hes_ordered) hes_work[12] += facts.ylp.autoEdges;',
                '''if (hes_ordered) hes_work[12] += gmem_pstate.hes_saved_edges;
                                    if (hes_tiled_order) hes_work[15] += gmem_pstate.hes_saved_edges;
                                    if (hes_tiled && tile_clip != pass_clip) ++hes_work[16];''')

    # NativeMetal has already validated UBWC and raised align_w/h to cover
    # the compression block size. Only refine a clip with identical alignment.
    bounds=pm/'HesTileBounds.h'
    h=replace(bounds.read_text(), 'const NmA740GmemTilePlan &p) {',
              'const NmA740GmemTilePlan &p, bool tiled) {')
    h=replace(h,'!color_bytes(rp) || rp.colors[0].layout != NM_LAYOUT_LINEAR ||',
              '!color_bytes(rp) || (!tiled && rp.colors[0].layout != NM_LAYOUT_LINEAR) ||')
    bounds.write_text(h)
    s=replace(s,'hes_bounds.begin(rp, plan);',
              '''hes_bounds.begin(rp, plan, hes_tiled &&
                                    align_w==HesTileBounds::W && align_h==HesTileBounds::H);''')
    # Reuse WK24's fixed packet size. Count only recorded barriers actually
    # omitted on each executed tile, never speculative GMEM candidates.
    i=s.index('                            if (hes_estimate && hes_eligible && scissor_clip.active &&')
    j=s.index('++hes_work[15];',i)+len('++hes_work[15];')
    if j-i>470 or 'NM_LOAD_ACTION_DONT_CARE' not in s[i:j]:
        raise ValueError('A840 discard clip counter changed')
    s=s[:i]+s[j:]
    s=replace(s,'''                                    if (pass_draw_count==1u) ++hes_work[16];
                                    if (rp.colors[0].layout!=NM_LAYOUT_LINEAR) ++hes_work[17];''',
              '''                                    if (fb_fetch_barrier_count && fused_spans.size()==1u &&
                                        facts.ylp.autoEdges==fb_fetch_barrier_count) ++hes_work[17];''')
    path.write_text(s)
