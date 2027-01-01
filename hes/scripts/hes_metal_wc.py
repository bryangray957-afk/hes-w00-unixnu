"""Baldur owned-cache Layer 2, negotiated per HES WindowServer texture."""
from hes_baldur import replace

SWITCH = 'HES_DISABLE_CHECKED_WC'


# The bootstrap capability alone is never evidence of a BO's cache mode.
# Rust keeps the original visibility flags. Every publish or invalidate
# still reaches the normal cache state machine, even for a verified BO.
PRELUDE = r'''
const HES_OWNED_WC_MAP: u32 = 0x48574331;
std::thread_local! {
    static HES_WS_TRAFFIC: core::cell::Cell<(u64,u64)> = const { core::cell::Cell::new((0,0)) };
}

pub fn hes_take_ws_traffic() -> u64 {
    let (wc, cached)=HES_WS_TRAFFIC.with(|v| v.replace((0,0)));
    ((wc >> 19).min(511)) | ((cached >> 19).min(511) << 9)
}

fn hes_note_ws_traffic(bo: &XnuBo, bytes: u64) {
    if bytes < (1 << 20) || bo.is_imported ||
        bo.token.kind != native_metal_schema::ResourceKind::Texture2D as u16 { return; }
    HES_WS_TRAFFIC.with(|v| {
        let (wc, cached)=v.get();
        v.set(if bo.hes_checked_wc { (wc.saturating_add(bytes), cached) }
              else { (wc, cached.saturating_add(bytes)) });
    });
}

fn hes_try_wc(ws: bool, flags: u32, req: &ResourceAllocRequest) -> bool {
    if !ws || flags & 0x40000000 == 0 || flags & params_flags::OWNED_COHERENT != 0
        || req.kind != native_metal_schema::ResourceKind::Texture2D as u16
        || req.size_bytes < 1 << 20 || req.external_handle.is_some() {
        return false;
    }
    static DISABLE: std::sync::OnceLock<bool> = std::sync::OnceLock::new();
    !*DISABLE.get_or_init(|| {
        matches!(std::env::var("HES_DISABLE_CHECKED_WC").as_deref(),
                 Ok(v) if !v.is_empty() && v != "0")
    })
}

// Retry only a rejected capability probe, never a transport fault or an
// allocation failure. The kernel rejects the flag before installing a PTE.
fn hes_map_texture(
    allowed: bool,
    req: &mut NativeAdrenoAbiBoMap,
    rep: &mut NativeAdrenoAbiBoMapReply,
    mut map: impl FnMut(&NativeAdrenoAbiBoMap, &mut NativeAdrenoAbiBoMapReply)
        -> Result<usize, XnuAdrenoError>,
) -> (Result<usize, XnuAdrenoError>, bool) {
    if !allowed || req.reserved != 0 || req.writeback != 0 ||
        req.shareability != map_perm::SHARE_OUTER ||
        req.permissions != (map_perm::READ | map_perm::WRITE) {
        return (map(req, rep), false);
    }
    req.reserved = HES_OWNED_WC_MAP;
    let result = map(req, rep);
    req.reserved = 0;
    const UNSUPPORTED: i32 = 0xe000_02c7u32 as i32;
    const BAD_ARGUMENT: i32 = 0xe000_02c2u32 as i32;
    if matches!(result, Err(XnuAdrenoError::IoKitError {
        method: method::BO_MAP, status: UNSUPPORTED | BAD_ARGUMENT,
    })) {
        *rep = NativeAdrenoAbiBoMapReply::default();
        return (map(req, rep), false);
    }
    let proven = result == Ok(core::mem::size_of::<NativeAdrenoAbiBoMapReply>())
        && rep.iova == req.iova;
    (result, proven)
}

impl XnuBo {
    #[inline]
    fn hes_wc_sync(&self) -> bool {
        if !self.hes_checked_wc || self.is_imported ||
            self.token.kind != native_metal_schema::ResourceKind::Texture2D as u16 {
            return false;
        }
        // WC CPU and outer-shareable NC GPU. Publish prior writes or
        // acquire completed reads. Do not tell the planner this is WB-IS.
        #[cfg(target_arch = "aarch64")]
        unsafe { core::arch::asm!("dsb sy", options(nostack, preserves_flags)); }
        #[cfg(not(target_arch = "aarch64"))]
        core::sync::atomic::fence(core::sync::atomic::Ordering::SeqCst);
        true
    }
}
'''


def backend(s):
    anchor = 'unsafe impl Send for XnuBo {}'
    s = replace(s, anchor, anchor + '\n' + PRELUDE)
    s = replace(s, '    is_imported: bool,\n    descriptor:',
                '    is_imported: bool,\n    hes_checked_wc: bool,\n    descriptor:')
    # Carry the request across the unlocked IOKit window, returning the
    # proof only in the mapped handle that owns this CPU lease and IOVA.
    s = replace(s, 'pub struct PreparedOwnedBoAlloc {',
                'pub struct PreparedOwnedBoAlloc {\n    hes_try_wc: bool,')
    s = replace(s, 'pub struct PreparedOwnedBoAllocMapped {',
                'pub struct PreparedOwnedBoAllocMapped {\n    hes_checked_wc: bool,')
    s = replace(s, '        Ok(PreparedOwnedBoAlloc {', '''        Ok(PreparedOwnedBoAlloc {
            hes_try_wc: hes_try_wc(self.is_ws_process, self.params.flags, req),''')
    s = replace(s, '    let map_req = NativeAdrenoAbiBoMap {\n        handle,\n        iova: prep.iova,',
                '    let mut map_req = NativeAdrenoAbiBoMap {\n        handle,\n        iova: prep.iova,')
    s = replace(s, '''    if let Err(e) = crate::transport::iokit::call_tunnel_raw(
        connect,
        selector,
        method::BO_MAP,
        as_bytes(&map_req),
        as_bytes_mut(&mut map_rep),
    ) {''', '''    let (map_res, hes_checked_wc) = hes_map_texture(
        prep.hes_try_wc, &mut map_req, &mut map_rep,
        |r, out| crate::transport::iokit::call_tunnel_raw(
            connect, selector, method::BO_MAP, as_bytes(r), as_bytes_mut(out)),
    );
    if let Err(e) = map_res {''')
    s = replace(s, '        result: Ok(PreparedOwnedBoAllocMapped {',
                '        result: Ok(PreparedOwnedBoAllocMapped {\n            hes_checked_wc,')
    s = replace(s, '                is_imported: false,\n                descriptor,',
                '                is_imported: false,\n                hes_checked_wc: mapped.hes_checked_wc,\n                descriptor,')
    # The locked path also services shared host imports. Never change the
    # request or fallback policy for those mappings.
    s = replace(s, '''        let mut map_res = self
            .transport
            .call_tunnel(method::BO_MAP, as_bytes(&map_req), as_bytes_mut(&mut map_rep));''',
                '''        let (mut map_res, hes_checked_wc) = hes_map_texture(
            !is_imported && hes_try_wc(self.is_ws_process, self.params.flags, req),
            &mut map_req, &mut map_rep,
            |r, out| self.transport.call_tunnel(method::BO_MAP, as_bytes(r), as_bytes_mut(out)),
        );''')
    s = replace(s, '                is_imported,\n                descriptor,',
                '                is_imported,\n                hes_checked_wc,\n                descriptor,')
    # Keep all validation and the full clear before either barrier.
    for anchor, prefix in [
        ('                    let clean_ptr = unsafe { ptr.add(byte_offset as usize) };',
         '''                    if self.is_ws_process { hes_note_ws_traffic(bo, clean_len); }
                    if bo.hes_wc_sync() { return Ok(()); }'''),
        ('                arm64_clean_dcache_range(ptr, total_len);',
         '''                if self.is_ws_process { hes_note_ws_traffic(bo, total_len as u64); }
                if bo.hes_wc_sync() { return Ok(()); }'''),
        ('                arm64_clean_invalidate_dcache_range(ptr, bo.size_bytes as usize);',
         '                if bo.hes_wc_sync() { return Ok(()); }'),
        ('                self.cpu_invalidate_count += 1;\n                return Ok(Some((ptr, bo.size_bytes as usize)));',
         '                if bo.hes_wc_sync() { return Ok(None); }'),
    ]:
        s = replace(s, anchor, prefix + '\n' + anchor)
    return s
