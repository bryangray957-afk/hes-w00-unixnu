// SPDX-License-Identifier: BSD-2-Clause-Patent
// Clean-room EDID 1.x + CTA-861 + DisplayID (Type I / Type VII) timing parser
// for HES-W00 external DisplayPort Alt Mode (SM8850P DPTX0 SST).
#include <stddef.h>
#include <stdint.h>
#include "HesEdid.h"

namespace {

static inline uint16_t le16(const uint8_t *p) {
    return static_cast<uint16_t>(p[0]) | (static_cast<uint16_t>(p[1]) << 8);
}

static inline uint32_t le24(const uint8_t *p) {
    return static_cast<uint32_t>(p[0]) |
           (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16);
}

static bool checksum_ok(const uint8_t *blk, unsigned n) {
    uint32_t sum = 0;
    for (unsigned i = 0; i < n; ++i) {
        sum += blk[i];
    }
    return (sum & 0xffu) == 0u;
}

static bool same_timing(const BaldurDpTiming &a, const BaldurDpTiming &b) {
    return a.width == b.width &&
           a.height == b.height &&
           a.pclk_khz == b.pclk_khz &&
           a.h_front_porch == b.h_front_porch &&
           a.h_sync_width == b.h_sync_width &&
           a.h_back_porch == b.h_back_porch &&
           a.v_front_porch == b.v_front_porch &&
           a.v_sync_width == b.v_sync_width &&
           a.v_back_porch == b.v_back_porch &&
           a.hsync_pos == b.hsync_pos &&
           a.vsync_pos == b.vsync_pos;
}

static bool push_timing(BaldurDpTiming *out, unsigned &count, unsigned limit,
                        const BaldurDpTiming &t) {
    if (!t.width || !t.height || !t.pclk_khz || !t.h_sync_width || !t.v_sync_width) {
        return false;
    }
    if (t.width > 8192u || t.height > 4320u) {
        return false;
    }
    for (unsigned i = 0; i < count; ++i) {
        if (same_timing(out[i], t)) {
            return false;
        }
    }
    if (count >= limit) {
        return false;
    }
    out[count++] = t;
    return true;
}

static void parse_dtd(const uint8_t *d, BaldurDpTiming *out, unsigned &count, unsigned limit) {
    const uint32_t pclk_10khz = le16(d);
    if (!pclk_10khz) {
        return;
    }
    // Reject interlaced DTDs (byte 17 bit 7).
    if (d[17] & 0x80u) {
        return;
    }
    const uint32_t h_active = static_cast<uint32_t>(d[2]) | (static_cast<uint32_t>(d[4] & 0xf0u) << 4);
    const uint32_t h_blank  = static_cast<uint32_t>(d[3]) | (static_cast<uint32_t>(d[4] & 0x0fu) << 8);
    const uint32_t v_active = static_cast<uint32_t>(d[5]) | (static_cast<uint32_t>(d[7] & 0xf0u) << 4);
    const uint32_t v_blank  = static_cast<uint32_t>(d[6]) | (static_cast<uint32_t>(d[7] & 0x0fu) << 8);
    const uint32_t h_fp     = static_cast<uint32_t>(d[8]) | (static_cast<uint32_t>(d[11] & 0xc0u) << 2);
    const uint32_t h_sw     = static_cast<uint32_t>(d[9]) | (static_cast<uint32_t>(d[11] & 0x30u) << 4);
    const uint32_t v_fp     = static_cast<uint32_t>(d[10] >> 4) | (static_cast<uint32_t>(d[11] & 0x0cu) << 2);
    const uint32_t v_sw     = static_cast<uint32_t>(d[10] & 0x0fu) | (static_cast<uint32_t>(d[11] & 0x03u) << 4);
    if (!h_active || !v_active || !h_blank || !v_blank || !h_sw || !v_sw) {
        return;
    }
    if (h_fp + h_sw >= h_blank || v_fp + v_sw >= v_blank) {
        return;
    }
    const uint32_t h_bp = h_blank - h_fp - h_sw;
    const uint32_t v_bp = v_blank - v_fp - v_sw;
    const uint64_t h_tot = static_cast<uint64_t>(h_active) + h_blank;
    const uint64_t v_tot = static_cast<uint64_t>(v_active) + v_blank;
    const uint64_t total = h_tot * v_tot;
    if (!total) {
        return;
    }
    const uint32_t pclk_khz = pclk_10khz * 10u;
    const uint64_t hz = (static_cast<uint64_t>(pclk_khz) * 1000ull + total / 2ull) / total;
    if (hz < 10ull || hz > 480ull) {
        return;
    }
    // Digital separate sync polarity (flags bits 4:3 == 11, bit 2 vsync+, bit 1 hsync+).
    const bool digital_sep = (d[17] & 0x18u) == 0x18u;
    BaldurDpTiming t{};
    t.width = h_active;
    t.height = v_active;
    t.refresh_hz = static_cast<uint32_t>(hz);
    t.pclk_khz = pclk_khz;
    t.h_front_porch = static_cast<uint16_t>(h_fp);
    t.h_sync_width = static_cast<uint16_t>(h_sw);
    t.h_back_porch = static_cast<uint16_t>(h_bp);
    t.v_front_porch = static_cast<uint16_t>(v_fp);
    t.v_sync_width = static_cast<uint16_t>(v_sw);
    t.v_back_porch = static_cast<uint16_t>(v_bp);
    t.hsync_pos = (digital_sep && (d[17] & 0x02u)) ? 1u : 0u;
    t.vsync_pos = (digital_sep && (d[17] & 0x04u)) ? 1u : 0u;
    (void)push_timing(out, count, limit, t);
}

struct CtaVic {
    uint8_t vic;
    uint16_t w, h, hz;
    uint32_t pclk_khz;
    uint16_t hfp, hsw, hbp;
    uint16_t vfp, vsw, vbp;
    uint8_t hpos, vpos;
};

// Standard progressive CTA-861-G video timings.
static const CtaVic kCtaVics[] = {
    {   1,  640,  480,  60,  25175,   16,  96,  48, 10,  2,  33, 0, 0 },
    {   2,  720,  480,  60,  27000,   16,  62,  60,  9,  6,  30, 0, 0 },
    {   3,  720,  480,  60,  27000,   16,  62,  60,  9,  6,  30, 0, 0 },
    {   4, 1280,  720,  60,  74250,  110,  40, 220,  5,  5,  20, 1, 1 },
    {  16, 1920, 1080,  60, 148500,   88,  44, 148,  4,  5,  36, 1, 1 },
    {  19, 1280,  720,  50,  74250,  440,  40, 220,  5,  5,  20, 1, 1 },
    {  31, 1920, 1080,  50, 148500,  528,  44, 148,  4,  5,  36, 1, 1 },
    {  32, 1920, 1080,  24,  74250,  638,  44, 148,  4,  5,  36, 1, 1 },
    {  33, 1920, 1080,  25,  74250,  528,  44, 148,  4,  5,  36, 1, 1 },
    {  34, 1920, 1080,  30,  74250,   88,  44, 148,  4,  5,  36, 1, 1 },
    {  63, 1920, 1080, 120, 297000,   88,  44, 148,  4,  5,  36, 1, 1 },
    {  64, 1920, 1080, 100, 297000,  528,  44, 148,  4,  5,  36, 1, 1 },
    {  93, 3840, 2160,  24, 297000, 1276,  88, 296,  8, 10,  72, 1, 1 },
    {  94, 3840, 2160,  25, 297000, 1056,  88, 296,  8, 10,  72, 1, 1 },
    {  95, 3840, 2160,  30, 297000,  176,  88, 296,  8, 10,  72, 1, 1 },
    {  96, 3840, 2160,  50, 594000, 1056,  88, 296,  8, 10,  72, 1, 1 },
    {  97, 3840, 2160,  60, 594000,  176,  88, 296,  8, 10,  72, 1, 1 },
    {  98, 4096, 2160,  24, 297000, 1020,  88, 296,  8, 10,  72, 1, 1 },
    {  99, 4096, 2160,  25, 297000,  968,  88, 128,  8, 10,  72, 1, 1 },
    { 100, 4096, 2160,  30, 297000,   88,  88, 128,  8, 10,  72, 1, 1 },
    { 101, 4096, 2160,  50, 594000,  968,  88, 128,  8, 10,  72, 1, 1 },
    { 102, 4096, 2160,  60, 594000,   88,  88, 128,  8, 10,  72, 1, 1 },
    { 107, 3840, 2160,  60, 594000,  176,  88, 296,  8, 10,  72, 1, 1 },
    { 117, 3840, 2160, 100,1188000, 1056,  88, 296,  8, 10,  72, 1, 1 },
    { 118, 3840, 2160, 120,1188000,  176,  88, 296,  8, 10,  72, 1, 1 },
};

static void push_vic(uint8_t vic, BaldurDpTiming *out, unsigned &count, unsigned limit) {
    for (unsigned i = 0; i < sizeof(kCtaVics) / sizeof(kCtaVics[0]); ++i) {
        const CtaVic &v = kCtaVics[i];
        if (v.vic == vic) {
            BaldurDpTiming t{};
            t.width = v.w;
            t.height = v.h;
            t.refresh_hz = v.hz;
            t.pclk_khz = v.pclk_khz;
            t.h_front_porch = v.hfp;
            t.h_sync_width = v.hsw;
            t.h_back_porch = v.hbp;
            t.v_front_porch = v.vfp;
            t.v_sync_width = v.vsw;
            t.v_back_porch = v.vbp;
            t.hsync_pos = v.hpos;
            t.vsync_pos = v.vpos;
            (void)push_timing(out, count, limit, t);
            return;
        }
    }
}

static void parse_cta_ext(const uint8_t *blk, BaldurDpTiming *out, unsigned &count, unsigned limit) {
    if (blk[1] < 3u) {
        return;
    }
    const unsigned dtd_off = blk[2];
    if (dtd_off > 4u && dtd_off <= 127u) {
        unsigned off = 4u;
        while (off < dtd_off) {
            const uint8_t hdr = blk[off++];
            const unsigned tag = (hdr >> 5) & 0x07u;
            const unsigned blen = hdr & 0x1fu;
            if (off + blen > dtd_off) {
                break;
            }
            if (tag == 2u) {
                // CTA-861-G Short Video Descriptors.
                for (unsigned i = 0; i < blen; ++i) {
                    const uint8_t b = blk[off + i];
                    uint8_t vic = 0;
                    if (b >= 65u && b <= 219u && (b < 128u || b > 192u)) {
                        vic = b;
                    } else {
                        const uint8_t low = b & 0x7fu;
                        if (low >= 1u && low <= 64u) {
                            vic = low;
                        }
                    }
                    if (vic) {
                        push_vic(vic, out, count, limit);
                    }
                }
            }
            off += blen;
        }
    }
    if (dtd_off >= 4u && dtd_off <= 108u) {
        for (unsigned off = dtd_off; off + 18u <= 126u; off += 18u) {
            if (!(blk[off] | blk[off + 1])) {
                break;
            }
            parse_dtd(blk + off, out, count, limit);
        }
    }
}

static void parse_displayid_desc(const uint8_t *d, bool type7,
                                 BaldurDpTiming *out, unsigned &count, unsigned limit) {
    const uint32_t raw_pclk = le24(d);
    if (raw_pclk >= 0xffffffu) {
        return;
    }
    // Reject interlaced descriptors (options byte bit 4).
    if (d[3] & 0x10u) {
        return;
    }
    const uint64_t pclk_khz_64 = type7 ? (static_cast<uint64_t>(raw_pclk) + 1ull)
                                       : (static_cast<uint64_t>(raw_pclk) + 1ull) * 10ull;
    if (!pclk_khz_64 || pclk_khz_64 > 2000000ull) {
        return;
    }
    const uint32_t pclk_khz = static_cast<uint32_t>(pclk_khz_64);
    const uint32_t h_active = static_cast<uint32_t>(le16(d + 4)) + 1u;
    const uint32_t h_blank  = static_cast<uint32_t>(le16(d + 6)) + 1u;
    const uint32_t h_fp     = static_cast<uint32_t>(le16(d + 8) & 0x7fffu) + 1u;
    const uint8_t  h_pos    = (d[9] & 0x80u) ? 1u : 0u;
    const uint32_t h_sw     = static_cast<uint32_t>(le16(d + 10)) + 1u;
    const uint32_t v_active = static_cast<uint32_t>(le16(d + 12)) + 1u;
    const uint32_t v_blank  = static_cast<uint32_t>(le16(d + 14)) + 1u;
    const uint32_t v_fp     = static_cast<uint32_t>(le16(d + 16) & 0x7fffu) + 1u;
    const uint8_t  v_pos    = (d[17] & 0x80u) ? 1u : 0u;
    const uint32_t v_sw     = static_cast<uint32_t>(le16(d + 18)) + 1u;
    if (h_fp + h_sw >= h_blank || v_fp + v_sw >= v_blank) {
        return;
    }
    const uint32_t h_bp = h_blank - h_fp - h_sw;
    const uint32_t v_bp = v_blank - v_fp - v_sw;
    const uint64_t total = static_cast<uint64_t>(h_active + h_blank) *
                           static_cast<uint64_t>(v_active + v_blank);
    if (!total) {
        return;
    }
    const uint64_t hz = (static_cast<uint64_t>(pclk_khz) * 1000ull + total / 2ull) / total;
    if (hz < 10ull || hz > 480ull) {
        return;
    }
    BaldurDpTiming t{};
    t.width = h_active;
    t.height = v_active;
    t.refresh_hz = static_cast<uint32_t>(hz);
    t.pclk_khz = pclk_khz;
    t.h_front_porch = static_cast<uint16_t>(h_fp);
    t.h_sync_width = static_cast<uint16_t>(h_sw);
    t.h_back_porch = static_cast<uint16_t>(h_bp);
    t.v_front_porch = static_cast<uint16_t>(v_fp);
    t.v_sync_width = static_cast<uint16_t>(v_sw);
    t.v_back_porch = static_cast<uint16_t>(v_bp);
    t.hsync_pos = h_pos;
    t.vsync_pos = v_pos;
    (void)push_timing(out, count, limit, t);
}

static void parse_displayid_ext(const uint8_t *blk, BaldurDpTiming *out, unsigned &count, unsigned limit) {
    // Byte 0: EDID extension tag 0x70
    // Byte 1: DisplayID version/revision
    // Byte 2: payload length (0..121)
    // Byte 3: product type identifier
    // Byte 4: extension count
    // Bytes 5..5+len-1: data blocks
    // Byte 5+len: DisplayID section checksum over bytes 1..5+len inclusive
    const unsigned payload_len = blk[2];
    if (payload_len > 121u) {
        return;
    }
    if (!checksum_ok(blk + 1u, payload_len + 5u)) {
        return;
    }
    unsigned off = 5u;
    const unsigned end = 5u + payload_len;
    while (off + 3u <= end) {
        const uint8_t tag = blk[off];
        const unsigned blen = blk[off + 2u];
        off += 3u;
        if (off + blen > end) {
            break;
        }
        if (tag == 0x03u || tag == 0x22u) {
            const bool type7 = (tag == 0x22u);
            for (unsigned d = 0; d + 20u <= blen; d += 20u) {
                parse_displayid_desc(blk + off + d, type7, out, count, limit);
            }
        }
        off += blen;
    }
}

} // namespace

extern "C" unsigned hes_dp_timings(const uint8_t *edid, unsigned len,
                                   struct BaldurDpTiming *out, unsigned max_out) {
    if (!edid || !out || !max_out || len < 128u) {
        return 0u;
    }
    static const uint8_t kHeader[8] = { 0x00, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0x00 };
    for (unsigned i = 0; i < 8u; ++i) {
        if (edid[i] != kHeader[i]) {
            return 0u;
        }
    }
    if (edid[18] != 1u || !checksum_ok(edid, 128u)) {
        return 0u;
    }
    const unsigned limit = max_out < HES_EDID_TIMINGS ? max_out : HES_EDID_TIMINGS;
    unsigned count = 0u;

    // Parse Block 0's 4 DTD slots first so slot 0 remains preferred when valid.
    for (unsigned off = 54u; off <= 108u; off += 18u) {
        parse_dtd(edid + off, out, count, limit);
    }

    const unsigned blocks_available = len / 128u;
    const unsigned declared_blocks = 1u + (edid[126] < 3u ? edid[126] : 3u);
    const unsigned total_blocks = blocks_available < declared_blocks ? blocks_available : declared_blocks;
    for (unsigned b = 1u; b < total_blocks && count < limit; ++b) {
        const uint8_t *blk = edid + b * 128u;
        if (!checksum_ok(blk, 128u)) {
            continue;
        }
        if (blk[0] == 0x02u) {
            parse_cta_ext(blk, out, count, limit);
        } else if (blk[0] == 0x70u) {
            parse_displayid_ext(blk, out, count, limit);
        }
    }
    return count;
}
