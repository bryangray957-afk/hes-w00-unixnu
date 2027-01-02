// SPDX-License-Identifier: BSD-2-Clause-Patent
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "../dp/HesEdid.h"
#include "../dp/HesTiming.h"

static void fix_sum(uint8_t *blk, unsigned n) {
    uint8_t sum = 0;
    for (unsigned i = 0; i + 1 < n; ++i) sum = uint8_t(sum + blk[i]);
    blk[n - 1] = uint8_t(0u - sum);
}

static void put_dtd(uint8_t *d, uint32_t pclk_khz,
                    uint32_t h_act, uint32_t h_fp, uint32_t h_sw, uint32_t h_bp,
                    uint32_t v_act, uint32_t v_fp, uint32_t v_sw, uint32_t v_bp,
                    bool hpos, bool vpos, bool interlaced = false) {
    memset(d, 0, 18);
    const uint32_t p10 = pclk_khz / 10u;
    const uint32_t h_bl = h_fp + h_sw + h_bp;
    const uint32_t v_bl = v_fp + v_sw + v_bp;
    d[0] = uint8_t(p10);
    d[1] = uint8_t(p10 >> 8);
    d[2] = uint8_t(h_act);
    d[3] = uint8_t(h_bl);
    d[4] = uint8_t(((h_act >> 4) & 0xf0u) | ((h_bl >> 8) & 0x0fu));
    d[5] = uint8_t(v_act);
    d[6] = uint8_t(v_bl);
    d[7] = uint8_t(((v_act >> 4) & 0xf0u) | ((v_bl >> 8) & 0x0fu));
    d[8] = uint8_t(h_fp);
    d[9] = uint8_t(h_sw);
    d[10] = uint8_t(((v_fp & 0x0fu) << 4) | (v_sw & 0x0fu));
    d[11] = uint8_t(((h_fp >> 2) & 0xc0u) | ((h_sw >> 4) & 0x30u) |
                    ((v_fp >> 2) & 0x0cu) | ((v_sw >> 4) & 0x03u));
    d[17] = uint8_t(0x18u | (hpos ? 0x02u : 0u) | (vpos ? 0x04u : 0u) | (interlaced ? 0x80u : 0u));
}

static void put_did_desc(uint8_t *d, bool type7, uint32_t pclk_khz,
                         uint32_t h_act, uint32_t h_fp, uint32_t h_sw, uint32_t h_bp,
                         uint32_t v_act, uint32_t v_fp, uint32_t v_sw, uint32_t v_bp,
                         bool hpos, bool vpos, bool interlaced = false) {
    memset(d, 0, 20);
    const uint32_t p = (type7 ? pclk_khz : pclk_khz / 10u) - 1u;
    d[0] = uint8_t(p); d[1] = uint8_t(p >> 8); d[2] = uint8_t(p >> 16);
    d[3] = interlaced ? 0x10u : 0x00u;
    auto u16 = [&](unsigned o, uint32_t v) { d[o] = uint8_t(v); d[o + 1] = uint8_t(v >> 8); };
    u16(4, h_act - 1u);
    u16(6, h_fp + h_sw + h_bp - 1u);
    u16(8, (h_fp - 1u) | (hpos ? 0x8000u : 0u));
    u16(10, h_sw - 1u);
    u16(12, v_act - 1u);
    u16(14, v_fp + v_sw + v_bp - 1u);
    u16(16, (v_fp - 1u) | (vpos ? 0x8000u : 0u));
    u16(18, v_sw - 1u);
}

static void build_base(uint8_t *b0, uint8_t ext_count) {
    memset(b0, 0, 128);
    const uint8_t hdr[8] = { 0x00, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0x00 };
    memcpy(b0, hdr, 8);
    b0[18] = 1; b0[19] = 4;
    b0[126] = ext_count;
}

static bool safe_check(const BaldurDpTiming &t) {
    const uint32_t ht = t.width + t.h_front_porch + t.h_sync_width + t.h_back_porch;
    const uint32_t vt = t.height + t.v_front_porch + t.v_sync_width + t.v_back_porch;
    const uint32_t mhz = uint32_t((uint64_t(t.pclk_khz) * 1000000ull) / (uint64_t(ht) * vt));
    return hes_dp_mode_safe(t.width, t.height, ht, vt,
                            t.h_front_porch, t.v_front_porch,
                            t.h_sync_width, t.v_sync_width,
                            t.pclk_khz, mhz);
}

int main() {
    uint8_t edid[512] = {};
    BaldurDpTiming out[HES_EDID_TIMINGS] = {};

    // 1. Null / short / bad header / bad checksum
    assert(hes_dp_timings(nullptr, 128, out, HES_EDID_TIMINGS) == 0);
    assert(hes_dp_timings(edid, 64, out, HES_EDID_TIMINGS) == 0);
    assert(hes_dp_timings(edid, 128, out, 0) == 0);
    assert(hes_dp_timings(edid, 128, out, HES_EDID_TIMINGS) == 0);
    build_base(edid, 0);
    edid[127] = 0x55;
    assert(hes_dp_timings(edid, 128, out, HES_EDID_TIMINGS) == 0);

    // 2. Base block: 1080p60 preferred, duplicate 1080p60 deduped, interlaced rejected, 4K30 kept
    build_base(edid, 3);
    put_dtd(edid + 54, 148500, 1920, 88, 44, 148, 1080, 4, 5, 36, true, true, false);
    put_dtd(edid + 72, 148500, 1920, 88, 44, 148, 1080, 4, 5, 36, true, true, false); // dup
    put_dtd(edid + 90, 74250, 1920, 88, 44, 148, 540, 2, 5, 15, true, true, true);    // interlaced
    put_dtd(edid + 108, 297000, 3840, 176, 88, 296, 2160, 8, 10, 72, true, true, false);
    fix_sum(edid, 128);

    // 3. CTA-861 ext (block 1): VIC 16 (dup), VIC 63 (1080p120), VIC 95 (dup), VIC 97 (4K60) + DTD 2560x1440@60
    uint8_t *cta = edid + 128;
    cta[0] = 0x02; cta[1] = 0x03; cta[2] = 9;
    cta[4] = (2u << 5) | 4u; // Video Data Block, 4 SVDs
    cta[5] = 16 | 0x80u;     // native 1080p60 (dedup)
    cta[6] = 63;             // 1080p120
    cta[7] = 95;             // 4K30 (dedup)
    cta[8] = 97;             // 4K60
    put_dtd(cta + 9, 241500, 2560, 48, 32, 80, 1440, 3, 5, 33, true, false);
    fix_sum(cta, 128);

    // 4. DisplayID v1.3 Type I (block 2): 2560x1440@120 + interlaced rejected
    uint8_t *did1 = edid + 256;
    did1[0] = 0x70; did1[1] = 0x13; did1[2] = 43; did1[3] = 0; did1[4] = 0;
    did1[5] = 0x03; did1[6] = 0x00; did1[7] = 40;
    put_did_desc(did1 + 8, false, 497750, 2560, 48, 32, 80, 1440, 3, 5, 77, true, false, false);
    put_did_desc(did1 + 28, false, 148500, 1920, 88, 44, 148, 1080, 4, 5, 36, true, true, true);
    fix_sum(did1 + 1, 43 + 5);
    fix_sum(did1, 128);

    // 5. DisplayID v2.0 Type VII (block 3): 3840x2160@60 RB2 (533250 kHz exact 1 kHz unit)
    uint8_t *did2 = edid + 384;
    did2[0] = 0x70; did2[1] = 0x20; did2[2] = 23; did2[3] = 0; did2[4] = 0;
    did2[5] = 0x22; did2[6] = 0x00; did2[7] = 20;
    put_did_desc(did2 + 8, true, 533250, 3840, 48, 32, 80, 2160, 3, 5, 54, true, false, false);
    fix_sum(did2 + 1, 23 + 5);
    fix_sum(did2, 128);

    const unsigned n = hes_dp_timings(edid, 512, out, HES_EDID_TIMINGS);
    assert(n == 7);
    assert(out[0].width == 1920 && out[0].height == 1080 && out[0].refresh_hz == 60 && out[0].pclk_khz == 148500);
    assert(out[1].width == 3840 && out[1].height == 2160 && out[1].refresh_hz == 30 && out[1].pclk_khz == 297000);
    assert(out[2].width == 1920 && out[2].height == 1080 && out[2].refresh_hz == 120 && out[2].pclk_khz == 297000);
    assert(out[3].width == 3840 && out[3].height == 2160 && out[3].refresh_hz == 60 && out[3].pclk_khz == 594000);
    assert(out[4].width == 2560 && out[4].height == 1440 && out[4].refresh_hz == 60 && out[4].pclk_khz == 241500);
    assert(out[5].width == 2560 && out[5].height == 1440 && out[5].refresh_hz == 120 && out[5].pclk_khz == 497750);
    assert(out[6].width == 3840 && out[6].height == 2160 && out[6].refresh_hz == 60 && out[6].pclk_khz == 533250);
    for (unsigned i = 0; i < n; ++i) {
        assert(safe_check(out[i]));
    }

    // 6. max_out cap
    assert(hes_dp_timings(edid, 512, out, 3) == 3);

    // 7. Bad DisplayID section checksum ignored without losing earlier blocks
    did2[10] ^= 0xffu;
    fix_sum(did2, 128);
    assert(hes_dp_timings(edid, 512, out, HES_EDID_TIMINGS) == 6);

    // 8. Bad CTA checksum ignored without losing base/DisplayID blocks
    cta[10] ^= 0xffu;
    assert(hes_dp_timings(edid, 512, out, HES_EDID_TIMINGS) == 3);

    puts("HES EDID/CTA-861/DisplayID parser: DTD/VIC/TypeI/TypeVII/dedup/safety/bounds OK");
    return 0;
}
