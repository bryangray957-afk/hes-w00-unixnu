"""A840 GMEM framebuffer fetch runs in mixed WindowServer render passes."""
import shutil
from hes_baldur import OBJC, ROOT, replace
from hes_metal_tiles import ORDER_SWITCH

SWITCH = 'HES_DISABLE_A840_FETCH_RUNS'
STAMP = 'a840-ws-fetch-runs-v1'
PREFIX_SWITCH = 'HES_DISABLE_A840_ORDERED_PREFIX'
PREFIX_STAMP = 'a840-ws-ordered-prefix-v1'


def adapt(src):
    if not (src/'.hes-baldur-rev').is_file() or (src/'.git').exists():
        raise ValueError('expected staged HES renderer')
    pm = src/'cpp/pm4-a740/src'
    path = pm/'emitter.cpp'
    s = path.read_text()
    if ORDER_SWITCH not in s:
        raise ValueError('missing A840 tile order policy')
    shutil.copyfile(ROOT/'hes/gpu/HesFetchRuns.h',pm/'HesFetchRuns.h')
    s = replace(s,'#include "HesTiledPass.h"','#include "HesTiledPass.h"\n#include "HesFetchRuns.h"')
    s = replace(s,'        HesTiledPass tiled{};','        HesTiledPass tiled{};\n        HesFetchRuns runs{};')
    s = replace(s,'f.tiled.draw(f.ylp.reads);','f.tiled.draw(f.ylp.reads); f.runs.draw(f.ylp.reads);')
    s = replace(s,'f.tiled.edge();','f.tiled.edge(); f.runs.barrier();')
    s = replace(s,'                        const bool hes_tiled_order = hes_tiled && hes_slice && facts.tiled.ordered(facts);',
                '''                        static const bool hes_runs_on = [](){
                            const char *off=std::getenv("''' + SWITCH + '''");
                            return !off || !*off || *off=='0';
                        }();
                        const bool hes_uniform = hes_tiled && hes_slice && facts.tiled.ordered(facts);
                        const bool hes_runs = hes_runs_on && hes_tiled && hes_slice && !hes_uniform &&
                            facts.runs.eligible(facts);
                        const bool hes_tiled_order = hes_uniform || hes_runs;''')
    # Mixed passes enter a tile in normal mode. Every IB2 replay ends in
    # that same mode, even if the final primitive reads the framebuffer.
    s = replace(s,'const bool gmem_fb_order = raster_order_feedback || hes_ordered;',
                'const bool gmem_fb_order = raster_order_feedback || (hes_ordered && !hes_runs);')
    s = replace(s,'gmem_pstate.hes_enter_reader = hes_tiled_order && facts.tiled.prefix;',
                'gmem_pstate.hes_enter_reader = hes_uniform && facts.tiled.prefix;')
    anchor = '                            for (uint32_t j = ci + 1u; j < end_ci; ++j) {\n                                if (use_sds && body_sds_ctx.aborted) break;'
    s = replace(s,anchor,'''                            bool hes_run_reading=false;
                            auto hes_set_order = [&](bool on) -> NmEmitStatus {
                                if (on==hes_run_reading) return NM_EMIT_OK;
                                hes_run_reading=on;
                                // Same register fields as emit_gmem_pass_preamble.
                                return body_scratch.emit_reg32(GRAS_SC_CNTL(
                                    NM_PM4_CHIP,
                                    .single_prim_mode = on ? FLUSH_PER_OVERLAP_AND_OVERWRITE : NO_FLUSH,
                                    .raster_mode = TYPE_TILED,
                                    .raster_direction = LR_TB,
                                    .sequenced_thread_distribution = DIST_SCREEN_COORD,
                                    .ccusinglecachelinesize = 2,
                                ));
                            };
''' + anchor)
    anchor = '                                rst = emit_render_pass_inner_cmd(body_scratch, j, true, gmem_pstate);'
    s = replace(s,anchor,'''                                if (hes_runs && (op==NM_CMD_DRAW_PRIMITIVES ||
                                                 op==NM_CMD_DRAW_INDEXED_PRIMITIVES)) {
                                    // Only an executed draw changes ordering. Preserve
                                    // the first real barrier after every normal draw.
                                    const bool reads=gmem_pstate.cur_pipe_reads_fb;
                                    gmem_pstate.hes_enter_reader=!reads;
                                    rst=hes_set_order(reads);
                                    if (rst!=NM_EMIT_OK) return rst;
                                }
''' + anchor)
    anchor = '                            if (!use_sds || !body_sds_ctx.aborted) {\n                                if (gmem_pstate.oq_hw_open'
    s = replace(s,anchor,'''                            if (hes_runs && hes_run_reading) {
                                rst=hes_set_order(false);
                                if (rst!=NM_EMIT_OK) return rst;
                            }
''' + anchor)
    # Plain draws precede the first reader. Preserve the planner's
    # defer path, since its first real dependency still executes. When
    # readers start the pass first_fb_draw_has_prior_barrier is false.
    s = replace(s,'const bool defer_fb_tile_begin_sync = !hes_ordered &&',
                'const bool defer_fb_tile_begin_sync = (!hes_ordered || hes_runs) &&')
    # WK26 replaces one classifier with the actual savings in mixed passes.
    s = replace(s,'''                                    if (fb_fetch_barrier_count && fused_spans.size()==1u &&
                                        facts.ylp.autoEdges==fb_fetch_barrier_count) ++hes_work[17];
''','')
    anchor='                                    if (hes_tiled_order) hes_work[15] += gmem_pstate.hes_saved_edges;'
    s=replace(s,anchor,anchor+'\n                                    if (hes_runs) hes_work[17] += gmem_pstate.hes_saved_edges;')
    path.write_text(s)


def ordered_prefix(src):
    """Keep the tile load dependency, avoid ordering the same writer twice."""
    if not (src/'.hes-baldur-rev').is_file() or (src/'.git').exists():
        raise ValueError('expected staged HES renderer')
    path = src/'cpp/pm4-a740/src/emitter.cpp'
    s = path.read_text()
    # The test decodes the actual register write and both tile replays.
    # Never infer ordering from the shader or attachment format alone.
    for contract in (
        'const bool gmem_fb_order = raster_order_feedback || (hes_ordered && !hes_runs);',
        'const bool defer_fb_tile_begin_sync = (!hes_ordered || hes_runs) &&',
        'if (!hes_trimmed && !hes_ordered && cur_end_ci + 1u < hdr.command_count',
        'if (pstate.hes_ordered_body && c.inline_args[4] == HesTurnipPass::autoFetch)',
    ):
        if s.count(contract)!=1:
            raise ValueError('A840 ordered GMEM contract changed: '+contract)
    anchor = '                        const bool hes_tiled_order = hes_uniform || hes_runs;'
    s = replace(s,anchor,anchor+'''
                        static const bool hes_prefix_on = [](){
                            const char *off=std::getenv("''' + PREFIX_SWITCH + '''");
                            return !off || !*off || *off=='0';
                        }();
                        // The preamble already orders *all* primitives, including the
                        // leading writer, in this one-writer / readers-only pass. Keep
                        // each tile's load sync. Mixed runs start in NO_FLUSH, and
                        // still need the explicit transition in every replay.
                        const bool hes_prefix = hes_prefix_on && hes_runs_on && hes_uniform &&
                            facts.tiled.prefix && facts.runs.entries==1u &&
                            facts.runs.eligible(facts) && facts.draws<=32u &&
                            hw_vsc_disabled(limits.chip_id);''')
    s = replace(s,'gmem_pstate.hes_enter_reader = hes_uniform && facts.tiled.prefix;',
                'gmem_pstate.hes_enter_reader = hes_uniform && facts.tiled.prefix && !hes_prefix;')
    # WK27 records only the additional edge skipped on an actual tile.
    s = replace(s,'if (hes_runs) hes_work[17] += gmem_pstate.hes_saved_edges;',
                'if (hes_prefix && gmem_pstate.hes_saved_edges) ++hes_work[17];')
    path.write_text(s)


def window_timing(src):
    if not (src/'.hes-baldur-rev').is_file() or (src/'.git').exists():
        raise ValueError('expected staged HES renderer')
    path=src/OBJC
    s=path.read_text()
    header=(ROOT/'hes/gpu/HesUpdateTime.h').read_text().replace('#pragma once','')
    anchor='static HesWindowSubmit hesWindowSubmit;'
    s=replace(s,anchor,anchor+'\n'+header+'\nstatic HesUpdateTime hesUpdateTime;')
    s=replace(s,'''                if (pthread_main_np()) hesWindowSubmit.close();
                nm_v2_ws_drain_pending_submits();''','''                const bool mainUpdate = pthread_main_np() != 0;
                const uint64_t hsStart = mainUpdate && hesWindowSubmit.depth == 1 && hesWindowSubmit.active
                    ? hesWindowSubmit.start : 0;
                if (mainUpdate) hesWindowSubmit.close();
                const uint64_t hsDrain = hsStart ? clock_gettime_nsec_np(CLOCK_UPTIME_RAW) : 0;
                nm_v2_ws_drain_pending_submits();
                const uint64_t hsPosted = hsStart ? clock_gettime_nsec_np(CLOCK_UPTIME_RAW) : 0;''')
    s=replace(s,'                return finishOriginal(selfObj, finishSel, update, flags, debugInfo);',
              '''                const BOOL hsResult = finishOriginal(selfObj, finishSel, update, flags, debugInfo);
                if (hsStart) hesUpdateTime.finish(hsStart, hsDrain, hsPosted, clock_gettime_nsec_np(CLOCK_UPTIME_RAW));
                return hsResult;''')
    # Take the original counters at the original boundary. A retained send
    # right, not a texture, command buffer or device object, crosses queues.
    start=s.index('        // No per-frame IPC. Use the existing progress channel')
    end=s.index('#endif',start)
    prior=s[start:end]
    if prior.count('nm_hes_stage(')!=1 or 'hes_a840_cost_take(cost);' not in prior:
        raise ValueError('unexpected A840 work sample')
    s=s[:start]+'''        const bool hsPeriodic = !(n & 127u);
        if ((hsPeriodic || hesUpdateTime.pending.load(std::memory_order_relaxed)) &&
            self->_acceleratorPort && nm_v2_is_window_server_proc()) {
            struct Work { uint16_t counts[10]; } work{};
            if (hsPeriodic) {
                hes_a840_work_take(work.counts);
                uint16_t cost[6];
                hes_a840_cost_take(cost);
                for (unsigned i=0;i<5;++i) work.counts[2+i]=cost[i];
                work.counts[9]=cost[5];
            }
            static std::atomic_flag reporting = ATOMIC_FLAG_INIT;
            if (!reporting.test_and_set(std::memory_order_acquire)) {
                const uint64_t slow = hesUpdateTime.pending.exchange(0, std::memory_order_acquire);
                const io_service_t port = self->_acceleratorPort;
                if (IOObjectRetain(port) != KERN_SUCCESS) {
                    reporting.clear(std::memory_order_release);
                } else {
                    dispatch_async(dispatch_get_global_queue(QOS_CLASS_UTILITY, 0), ^{
                        if (hsPeriodic) {
                            for (unsigned i=0;i<10;++i)
                                nm_hes_stage(port, uint16_t(0x5400 + (i << 9) + work.counts[i]));
                        }
                        if (slow && HesUpdateTime::fresh(slow,clock_gettime_nsec_np(CLOCK_UPTIME_RAW))) {
                            for (unsigned i=0;i<6;++i)
                                nm_hes_stage(port, uint16_t(0x1000 + (i << 9) + ((slow >> (9*i)) & 511)));
                        }
                        IOObjectRelease(port);
                        reporting.clear(std::memory_order_release);
                    });
                }
            }
        }
'''+s[end:]
    path.write_text(s)
