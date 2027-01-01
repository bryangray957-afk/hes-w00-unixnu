// SPDX-License-Identifier: BSD-2-Clause-Patent
// End-to-end checks against HES's Gen8 PM4 implementation, without accessing the GPU.
static std::string transition_events(const std::vector<uint32_t>& words) {
    std::string line;
    for (size_t i = 0; i < words.size();) {
        const auto h = words[i++], type = h >> 28, n = type == 4 ? h & 127 : h & 0x7fff;
        if (!type) continue;
        assert((type == 4 || type == 7) && i + n <= words.size());
        if (type == 7) {
            switch ((h >> 16) & 127) {
            case CP_WAIT_FOR_IDLE: line += "I"; break;
            case CP_WAIT_MEM_WRITES: line += "W"; break;
            case CP_EVENT_WRITE7:
                assert(n);
                switch (words[i] & 0x3f) {
                case CCU_CLEAN_COLOR: line += "c"; break;
                case CCU_CLEAN_DEPTH: line += "d"; break;
                case CCU_RESOLVE_CLEAN: line += "r"; break;
                case CCU_INVALIDATE_COLOR: line += "C"; break;
                case CCU_INVALIDATE_DEPTH: line += "D"; break;
                case CACHE_CLEAN: line += "u"; break;
                case CACHE_INVALIDATE7: line += "U"; break;
                case CCU_END_RESOLVE_GROUP: line += "g"; break;
                case CCU_RESOLVE: line += "R"; break;
                }
                break;
            }
        }
        if (type == 4 && ((h >> 8) & 0x3ffff) == 0x88e5) {
            assert(n == 1 && (words[i] == 0x0fccd14c || words[i] == 0xced00ff0));
            line += words[i] == 0x0fccd14c ? "G" : "S";
        }
        i += n;
    }
    return line;
}

static void hes_geometry_and_switches() {
    using namespace nm::pm4;
    uint32_t n_pass = 0, n_vsc = 0, n_tiles = 0;
    for (unsigned format : {NM_FMT_BGRA8_UNORM, NM_FMT_RGBA16_FLOAT}) {
        const auto cpp = format == NM_FMT_RGBA16_FLOAT ? 8u : 4u;
        for (auto width : {1440u, 2304u, 1919u, 3072u}) {
            const auto height = width == 1440u ? 2304u : width == 2304u ? 1440u :
                                width == 1919u ? 1439u : 2048u;
            for (uint32_t count : {1u, 2u, 4u}) {
                for (bool vsc : {false, true}) {
                    IbLimits lim{};
                    lim.chip_id = NM_ADRENO840_CHIP_ID;
                    lim.emit_ib1_preamble = false;
                    lim.max_dwords_per_ib = 65536u;
                    IbWriter w(lim);
                    std::vector<uint32_t> expected_size, expected_dim;
                    for (uint32_t rep = 0; rep < 3u; ++rep) {
                        NmRenderPassBeginPayload rp{};
                        rp.render_mode = NM_RENDER_MODE_GMEM;
                        rp.color_count = count;
                        rp.sample_count = 1;
                        rp.render_width = width;
                        rp.render_height = height;
                        for (uint32_t k = 0; k < count; ++k) {
                            auto& a = rp.colors[k];
                            a.va = 0x180000000ull + k * 0x04000000ull;
                            a.width = width;
                            a.height = height;
                            a.stride_bytes = (width * cpp + 255u) & ~255u;
                            a.size_bytes = uint64_t(a.stride_bytes) * height;
                            a.pixel_format = format;
                            a.layout = NM_LAYOUT_LINEAR;
                            a.load_action = rep == 1 ? NM_LOAD_ACTION_LOAD : NM_LOAD_ACTION_CLEAR;
                            a.store_action = NM_STORE_ACTION_STORE;
                        }
                        NmA740GmemTilePlan p{};
                        assert(nm_a740_plan_gmem_tiles_mrt_for_chip(0x44010000, &rp, nullptr, 0, &p)
                               == NM_EMIT_ERR_UNSUPPORTED_FEATURE);
                        assert(nm_a740_plan_gmem_tiles_mrt_for_chip(0x44050a21, &rp, nullptr, 0, &p)
                               == NM_EMIT_ERR_UNSUPPORTED_FEATURE);
                        if ((height & 3) && rep == 1) {
                            assert(nm_a740_plan_gmem_tiles_mrt_for_chip(lim.chip_id, &rp, nullptr, 0, &p)
                                   == NM_EMIT_ERR_UNSUPPORTED_FEATURE);
                            for (uint32_t k = 0; k < count; ++k) {
                                auto& a = rp.colors[k];
                                a.size_bytes = uint64_t(a.stride_bytes) * ((height + 3u) & ~3u);
                            }
                        }
                        assert(nm_a740_plan_gmem_tiles_mrt_for_chip(lim.chip_id, &rp, nullptr, 0, &p)
                               == NM_EMIT_OK);
                        assert(p.total_tiles && p.total_tiles == p.tile_count_x * p.tile_count_y);
                        assert(p.bin_w % 96 == 0 && p.bin_h % 32 == 0);
                        assert(p.bin_w * p.tile_count_x >= width && p.bin_h * p.tile_count_y >= height);
                        if (count == 1 && width == 1440) {
                            assert(p.total_tiles == (cpp == 4 ? 1u : 2u));
                        }
                        uint64_t end = 0;
                        for (uint32_t k = 0; k < count; ++k) {
                            assert(p.color_cpp[k] == cpp && p.color_gmem_offset[k] >= end);
                            end = p.color_gmem_offset[k] + uint64_t(p.bin_w) * p.bin_h * cpp;
                            assert(end <= 0xFCC000);
                        }
                        assert(w.ensure_budget(16384, 0, 0, NM_IB_SEG_CONTAINS_RENDER_PASS) == NM_EMIT_OK);
                        w.set_pass_dirty_profile(true, false, false);
                        assert(emit_gmem_pass_preamble(w, rp, p) == NM_EMIT_OK);
                        NmA740VscPlan vp{};
                        if (vsc) {
                            constexpr uint64_t va = 0x1b0000000ull;
                            assert(plan_gmem_vsc_pipes(p, vp, NM_A740_VSC_MIN_BO_BYTES, lim.chip_id));
                            assert(emit_gmem_binning_pass_begin(w, rp, p, vp, va) == NM_EMIT_OK);
                            assert(emit_gmem_binning_pass_end(w, va, false, &vp, false) == NM_EMIT_OK);
                            ++n_vsc;
                        }
                        for (uint32_t y = 0; y < p.tile_count_y; ++y) {
                            for (uint32_t x = 0; x < p.tile_count_x; ++x) {
                                assert(emit_gmem_tile_begin(w, rp, p, x, y, 0, 0, 0, false, nullptr,
                                                            vsc ? &vp : nullptr) == NM_EMIT_OK);
                                assert(emit_gmem_tile_end_mrt(w, rp, p, nullptr, 0, nullptr, false) == NM_EMIT_OK);
                                ++n_tiles;
                            }
                        }
                        assert(emit_gmem_pass_epilogue(w) == NM_EMIT_OK);
                        expected_size.insert(expected_size.end(), p.total_tiles + vsc,
                                             (p.bin_w >> 5) | ((p.bin_h >> 4) << 16));
                        expected_dim.insert(expected_dim.end(), p.total_tiles + vsc,
                                            p.bin_w | (p.bin_h << 16));
                        expected_size.push_back(0);
                        expected_dim.push_back(0);
                        ++n_pass;
                    }
                    SegmentedBatch sb{};
                    assert(w.finish(sb) == NM_EMIT_OK && sb.segments.size() == 1);
                    assert(m7_check_a8xx_words(sb.words, "hes-a840-geometry") > 300);
                    assert(m7_count_ev7(sb.words, CACHE_FLUSH7) == 0u);
                    std::vector<uint32_t> values;
                    for (auto reg : {0xb304u, 0xb2d6u, 0xab06u, 0x8813u, 0x8814u, 0x8930u, 0x8931u,
                                     0x8932u, 0x8933u, 0x8934u, 0x8935u, 0x8936u, 0x8937u}) {
                        values.clear();
                        m7_collect_reg_values(sb.words, reg, values);
                        assert(values == (reg >= 0xab06 ? expected_size : expected_dim));
                    }
                    const auto events = transition_events(sb.words);
                    size_t offset = 0;
                    for (unsigned k = 0; k < 3; ++k) {
                        auto entry = events.find("cdrWICDIG", offset);
                        auto leave = events.find("S", offset);
                        assert(entry != std::string::npos && leave != std::string::npos && entry < leave);
                        auto body = events.substr(entry + 9, leave - entry - 9);
                        if (!body.ends_with("cdrWICDUI") && !body.ends_with("cdruWICDUI")) {
                            std::fprintf(stderr, "Unexpected GMEM drain, events=%s\n", events.c_str());
                            assert(false);
                        }
                        offset = leave + 1;
                    }
                    assert(events.find('G',offset) == std::string::npos);
                }
            }
        }
    }
    std::printf("HES A840 %u switches, %u binning passes, %u tiles, 13 dimension registers reset\n",
                n_pass, n_vsc, n_tiles);
}

static void hes_budget(const std::vector<uint8_t>& bytes, uint64_t as_gen, nm::pm4::IbLimits lim) {
    unsigned refused = 0, admitted = 0;
    for (uint32_t dwords = 256; dwords <= 6144; dwords += 32) {
        lim.max_dwords_per_ib = dwords;
        nm::pm4::SegmentedBatch sb{};
        auto status = nm::pm4::emit_command_batch(bytes.data(), bytes.size(), as_gen, lim, sb);
        if (status == NM_EMIT_OK) {
            ++admitted;
            assert(sb.segments.size() == 1);
            assert(sb.segments[0].word_count == sb.words.size());
            auto align = [](size_t v) { return (v + 15) & ~size_t(15); };
            assert(align(sb.words.size()) + align(sb.ib2_words.size()) <= dwords);
            m7_check_a8xx_words(sb.words, "hes-budget");
        } else {
            ++refused;
            if (status != NM_EMIT_ERR_UNSPLITTABLE_PASS && status != NM_EMIT_ERR_OUT_OF_CAPACITY) {
                std::fprintf(stderr, "cap=%u status=%d\n", dwords, int(status));
                assert(false);
            }
        }
    }
    assert(refused && admitted);
    std::printf("HES A840 PM4 bounds, %u admitted, %u refused\n", admitted, refused);
}
