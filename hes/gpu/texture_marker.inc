// Mirror the existing nil-texture diagnostics through the plugin's 16-bit
// progress marker. Do not send user strings, addresses, IDs or pixels.
#ifdef NM_V2_HOST_TEST
static std::atomic<unsigned> nm_hes_texture_last{0};
#endif
static void nm_hes_texture(NMV2DeviceState *st, MTLTextureDescriptor *desc, unsigned site,
                           int32_t rc, uint32_t fourcc=0) {
    const bool full = desc && desc.width==1440 && desc.height==2304;
    if (site>=49 && !full) return;
    const auto format = desc ? desc.pixelFormat : MTLPixelFormatInvalid;
    const unsigned fmt = format==MTLPixelFormatBGRA8Unorm ? 1 :
        format==MTLPixelFormatBGRA8Unorm_sRGB ? 2 : format==MTLPixelFormatRGBA16Float ? 3 :
        format==MTLPixelFormatRGBA8Unorm ? 4 : format==MTLPixelFormatRGBA8Unorm_sRGB ? 5 :
        format==MTLPixelFormatBGR10A2Unorm ? 6 : format==MTLPixelFormatInvalid ? 0 : 7;
    const unsigned rt = desc && (desc.usage & MTLTextureUsageRenderTarget) ? 8 : 0;
    const unsigned extra = site>=49 ?
        (fourcc==0x42475241 ? 1 : fourcc==0x26424741 ? 2 : fourcc==0x52476841 ? 3 : 0) :
        ((rc ? 4u : 0u) | (desc ? (unsigned(desc.storageMode)&3u) : 0u));
    const uint16_t value = (uint16_t)(0x2000u+(site<<8)+(fmt<<5)+(full?16:0)+rt+extra);
#ifdef NM_V2_HOST_TEST
    nm_hes_texture_last.store(value,std::memory_order_relaxed);
    (void)st;
#else
    if (!st || !st->_acceleratorPort) return;
    // Bound repeats in each process. A small texture must never consume
    // the only notification for the full desktop in the same format.
    static std::atomic<uint32_t> seen[51]{};
    static std::atomic<unsigned> count{0};
    const unsigned key=1u<<(fmt+(full?8u:0u)+(rt?16u:0u));
    if (count.load(std::memory_order_relaxed)>=16 ||
        (seen[site].load(std::memory_order_relaxed)&key) ||
        (seen[site].fetch_or(key,std::memory_order_relaxed)&key) ||
        count.fetch_add(1u,std::memory_order_relaxed)>=16) return;
    nm_hes_stage(st->_acceleratorPort, value);
#endif
}
