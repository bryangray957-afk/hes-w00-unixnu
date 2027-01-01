// SPDX-License-Identifier: MIT
// Rebind a retired GPU-only root without touching its pixel/flag planes.
// Original physical extent and mapping stay in the backend. The registry
// describes the new image, including a possibly smaller logical extent.
#[unsafe(no_mangle)]
pub extern "C" fn nm_hes_rebind_private(
    dev: *mut NmV2Device, id:u64, generation:u32, kind:u16, flags:u16,
    bytes:u64, layout:u16, format:u16, width:u32, height:u32, stride:u32, samples:u32,
) -> i32 {
    guard_ffi(|| {
        use native_metal_schema::PixelFormat as P;
        if dev.is_null() || id==0 || kind!=native_metal_schema::ResourceKind::Texture2D as u16 ||
            bytes==0 || width==0 || height==0 || stride==0 || !matches!(samples,1|2|4) {
            return NM_V2_ERR_INVALID_ARG;
        }
        let color=|fmt| matches!(fmt, x if x==P::Rgba16Float as u16 || x==P::Bgra8Unorm as u16 ||
            x==P::Rgba8Unorm as u16 || x==P::Bgra8UnormSrgb as u16 || x==P::Rgba8UnormSrgb as u16 ||
            x==P::R8Unorm as u16 || x==P::Rg8Unorm as u16);
        let ubwc=ImageLayout::Ubwc4 as u16;
        let tiled=ImageLayout::Tiled6_3 as u16;
        let linear=ImageLayout::Linear as u16;
        // Validate the request before taking the device mutex. An undersized
        // flag plane must never reach the deferred GPU initialization list.
        let new_layout=if layout==ubwc {
            let Some(u)=metal_plan::compute_ubwc4_layout(width,height,format,samples,1,1)
                else {return NM_V2_ERR_INVALID_ARG;};
            if u.total_bo_bytes!=bytes || u.pixel_pitch!=stride || u.flag_total_bytes==0 ||
                u.flag_total_bytes!=u64::from(u.flag_layer_size) ||
                u.flag_total_bytes!=u.pixel_offset || u.pixel_offset>=bytes {
                return NM_V2_ERR_INVALID_ARG;
            }
            ImageLayout::Ubwc4
        } else if samples!=1 || !color(format) {
            return NM_V2_ERR_INVALID_ARG;
        } else if layout==tiled {
            if !metal_plan::compute_tiled63_layout(width,height,format,1,1)
                .is_some_and(|t|t.total_bo_bytes==bytes && t.pixel_pitch==stride) {
                return NM_V2_ERR_INVALID_ARG;
            }
            ImageLayout::Tiled6_3
        } else if layout==linear {
            let pitch=u64::from(stride);
            let rows=u64::from(height);
            if width>16384 || height>16384 || pitch&63!=0 ||
               pitch<metal_plan::format_tight_row_bytes(format,width) ||
               (bytes!=pitch*rows && bytes!=pitch*((rows+3)&!3)) {
                return NM_V2_ERR_INVALID_ARG;
            }
            ImageLayout::Linear
        } else {return NM_V2_ERR_INVALID_ARG;};

        let d=unsafe{&*dev};
        let tok=token_from_raw(id,generation,kind,flags);
        let Ok(mut g)=d.inner.lock() else {return NM_V2_ERR_FAULT;};
        if !g.backend.hes_gpu_only(tok) || g.is_view_token(id) ||
           g.pending_bo_free_retries.iter().any(|t|*t==tok) {return NM_V2_ERR_INVALID_ARG;}
        let Ok(r)=g.registry.get_live(tok) else {return NM_V2_ERR_INVALID_ARG;};
        let old=r.descriptor;
        let capacity=old.gpu_addr.size_bytes;
        let prior_samples=g.tiled_sample_counts.get(&id).copied().unwrap_or(1);
        let prior_bytes=if r.logical_size_bytes!=0 {r.logical_size_bytes} else {capacity};
        if r.active_leases!=0 || r.parent_token.is_some() || r.heap_range.is_some() ||
           r.explicit_ubwc.is_some() || old.gpu_addr.address_space_generation!=g.backend.address_space_generation() ||
           old.visibility.cpu_access_mask!=0 || (old.visibility.gpu_access_mask&3)!=3 ||
           capacity<bytes || capacity-bytes>bytes.min(8<<20) || prior_bytes>capacity {
            return NM_V2_ERR_INVALID_ARG;
        }
        let switched=old.layout!=layout;
        if switched && (samples!=1 || prior_samples!=1 || !color(format) || !color(old.pixel_format) ||
            ![linear,tiled,ubwc].contains(&old.layout)) {
            return NM_V2_ERR_INVALID_ARG;
        }
        let changed=switched || old.pixel_format!=format || old.width!=width ||
            old.height!=height || old.stride_bytes!=stride || prior_bytes!=bytes || prior_samples!=samples;
        let clear_old=r.needs_ubwc_flag_init;
        if changed {
            let Ok((va,len))=g.registry.redescribe_live_for_reuse(tok,bytes,new_layout,
                format,width,height,stride) else {return NM_V2_ERR_PLAN;};
            if prior_samples!=samples {
                if samples==1 {g.tiled_sample_counts.remove(&id);}
                else {g.tiled_sample_counts.insert(id,samples);}
            }
            if va!=0 && len!=0 {g.pending_lrz_invalidations.push((va,len));}
        }
        if layout==ubwc {
            // Only a successful GPU submission retires this marker.
            g.registry.set_needs_ubwc_flag_init(id,true);
            if g.backend.hes_window_server(){hes_ubwc_note(3);}
        } else if clear_old {
            g.registry.clear_needs_ubwc_flag_init(id);
        }
        if g.backend.hes_window_server(){
            hes_reuse_note(switched,changed);
        }
        NM_V2_OK
    })
}
