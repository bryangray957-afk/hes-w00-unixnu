// SPDX-License-Identifier: BSD-2-Clause-Patent
// A8xx by-region GMEM dependency, following Turnip's tu6_emit_flushes
// (src/freedreno/vulkan/tu_cmd_buffer.cc). The two labels bracket the
// slice event. None of the packets writes RAM or signals retirement.
NmEmitStatus IbWriter::hes_emit_slice_fence() {
    const bool saved = in_barrier_emit_;
    in_barrier_emit_ = true;
    NmEmitStatus rc = NM_EMIT_OK;
    for (unsigned i = 0; i != 3; ++i) {
        const auto ev = CP_EVENT_WRITE7_0(
            .event = i == 1 ? SUBPASS_SLICE_FENCE : DEBUG_LABEL,
            .write_src = EV_WRITE_USER_32B, .write_dst = EV_DST_RAM);
        const uint32_t payload = static_cast<uint32_t>(ev.value);
        rc = emit_pkt7(CP_EVENT_WRITE7, &payload, 1);
        if (rc != NM_EMIT_OK) break;
    }
    // A local dependency never satisfies an unrelated WFI, UCHE clean
    // or invalidate. Preserve the writer's dirty-state accounting.
    in_barrier_emit_ = saved;
    if (rc == NM_EMIT_OK) ++hes_slice_count;
    return rc;
}
