// SPDX-License-Identifier: MIT
// Appended only to the host-mock bridge for tests, never to the plugin.
#[cfg(test)]
mod hes_desktop_pool {
    use super::*;
    use native_metal_schema::PixelFormat;

    #[test]
    fn ubwc_work_note_only_overwrites_unused_ca_slots() {
        let values=[u32::MAX,0,4,512];
        let mut words=[0xa55a5aa5;30];
        hes_ubwc_pack(&mut words,values);
        assert_eq!(&words[..8],&[0x1ff01ff,0x1f01ff,0,0,4,0,65536,0]);
        assert!(words[8..].iter().all(|&v|v==0xa55a5aa5));
    }

    #[test]
    fn owned_ubwc_never_needs_a_cpu_view() {
        use backend_xnu_adreno::{abi::method,transport::MockXnuTransport};
        let kind=ResourceKind::Texture2D as u16;
        let layout=ImageLayout::Ubwc4 as u16;
        for fail_token in [true,false] {
            let mut mock=MockXnuTransport::default();
            mock.fail_method=fail_token.then_some(method::BO_CPU_MAP);
            mock.fail_map_cpu_view=!fail_token;
            let dev=device_create_with_backend(XnuAdrenoBackend::new(mock,1).unwrap());
            let d=unsafe{&*dev};
            assert!(metal_plan::compute_ubwc4_layout(256,128,PixelFormat::R8Unorm as u16,1,1,1).is_none());
            // Includes the exact-size retry, sub-MiB compute textures, depth
            // and an unaligned extent. Disable each CPU mapping step in turn.
            for (w,h,p,samples) in [
                (160,128,PixelFormat::Rgba8Unorm,1),
                (256,128,PixelFormat::Rg8Unorm,1),
                (321,193,PixelFormat::Bgra8UnormSrgb,1),
                (327,251,PixelFormat::Rgba16Float,1),
                (512,384,PixelFormat::Depth16Unorm,2),
                (512,384,PixelFormat::Depth32Float,4),
            ] {
                let fmt=p as u16;
                let u=metal_plan::compute_ubwc4_layout(w,h,fmt,samples,1,1).unwrap();
                let allocate=|mask,size,ptr:&mut NmV2ResourceInfo| {
                    nm_v2_resource_alloc_ex(dev,kind,size,4096,fmt,layout,w,h,u.pixel_pitch,
                        0,mask,core::ptr::null_mut(),ptr)
                };
                for mask in [0xb3,0xf3] {
                    let mut x=NmV2ResourceInfo::default();
                    assert_eq!(allocate(mask,u.total_bo_bytes,&mut x),NM_V2_OK,"{w}x{h} fmt={fmt} samples={samples}");
                    assert!(x.cpu_ptr.is_null() && x.size_bytes>=u.total_bo_bytes);
                    let t=token_from_raw(x.token_id,x.token_generation,x.token_kind,x.token_flags);
                    assert_eq!(nm_v2_resource_set_sample_count(dev,t.id,samples),NM_V2_OK);
                    {
                        let g=d.inner.lock().unwrap();
                        assert!(g.backend.hes_gpu_only(t));
                        let init=g.registry.ubwc_flag_init_target(t.id).unwrap();
                        assert_eq!(init.flag_bytes,u.flag_total_bytes);
                        assert_eq!(init.owner_token,t);
                        if samples!=1 {assert!(!init.can_clear_color);}
                    }
                    let reset=|s|nm_hes_reset_ubwc_flags(dev,t.id,t.generation,t.kind,t.flags,
                        w,h,fmt,s,u.pixel_pitch,0,0,0);
                    assert_ne!(reset(if samples==1 {2}else{1}),NM_V2_OK);
                    assert_eq!(reset(samples),NM_V2_OK);
                    assert_eq!(nm_v2_resource_destroy(dev,t.id,t.generation,t.kind,t.flags),NM_V2_OK);
                }
                let mut invalid=NmV2ResourceInfo::default();
                assert_eq!(allocate(0xb3,u.total_bo_bytes+4096,&mut invalid),NM_V2_ERR_INVALID_ARG);
                assert_ne!(allocate(3,u.total_bo_bytes,&mut invalid),NM_V2_OK);
            }
            for (levels,layers) in [(5,1),(1,4),(4,3)] {
                let (w,h,fmt)=(319,257,PixelFormat::Rgba8Unorm as u16);
                let u=metal_plan::compute_ubwc4_layout(w,h,fmt,1,levels,layers).unwrap();
                let mut x=NmV2ResourceInfo::default();
                let mask=0xb3|(levels<<8)|(layers<<12);
                for bits in [mask|0x40,mask&0xfff,mask&!0xf00] {
                    assert_eq!(nm_v2_resource_alloc_ex(dev,kind,u.total_bo_bytes,4096,fmt,layout,
                        w,h,u.pixel_pitch,0,bits,core::ptr::null_mut(),&mut x),NM_V2_ERR_INVALID_ARG);
                }
                assert_eq!(nm_v2_resource_alloc_ex(dev,kind,u.total_bo_bytes,4096,fmt,layout,
                    w,h,u.pixel_pitch,0,mask,core::ptr::null_mut(),&mut x),NM_V2_OK);
                assert!(x.cpu_ptr.is_null());
                assert_eq!(nm_v2_resource_set_ubwc_explicit(dev,x.token_id,x.gpu_va+u.pixel_offset,
                    x.gpu_va,u.flag_pitch,u.flag_layer_size),NM_V2_OK);
                let t=token_from_raw(x.token_id,x.token_generation,x.token_kind,x.token_flags);
                {
                    let g=d.inner.lock().unwrap();
                    assert!(g.backend.hes_gpu_only(t));
                    let init=g.registry.ubwc_flag_init_target(t.id).unwrap();
                    assert_eq!(init.flag_bytes,u.flag_total_bytes);
                    assert!(!init.can_clear_color);
                }
                assert_eq!(nm_v2_resource_destroy(dev,t.id,t.generation,t.kind,t.flags),NM_V2_OK);
            }
            nm_v2_device_destroy(dev);
        }
    }

    #[test]
    fn batched_residency_masks_and_order() {
        let backend=XnuAdrenoBackend::new(backend_xnu_adreno::transport::MockXnuTransport::default(),1).unwrap();
        let dev=device_create_with_backend(backend);
        let mut batch=core::ptr::null_mut();
        assert_eq!(nm_v2_batch_create(dev,&mut batch),NM_V2_OK);
        let mut list=Vec::new();
        for flag in [0u32,1,0x101,0x200,0x400,0x700,0x800,0x801] {
            let mut expected=ACCESS_READ;
            if flag&1!=0 {expected|=ACCESS_WRITE;}
            if flag&0x100!=0 {expected|=metal_plan::USE_RESOURCE_STAGE_VERTEX;}
            if flag&0x200!=0 {expected|=metal_plan::USE_RESOURCE_STAGE_FRAGMENT;}
            if flag&0x400!=0 {expected|=metal_plan::USE_RESOURCE_STAGE_COMPUTE;}
            if flag&0x800!=0 {expected|=metal_plan::USE_RESOURCE_LEASE_ONLY;}
            assert_eq!(decode_use_resource_mask(flag),expected);
            for id in 0..18 {
                list.push(NmV2UseResourceItem{token_id:id,token_gen:1,token_kind:1,token_flags:0,usage_flags:flag,reserved:0});
            }
        }
        unsafe {
            assert_eq!(nm_v2_batch_use_resources_batch(batch,core::ptr::null(),1),NM_V2_ERR_INVALID_ARG);
            assert_eq!(nm_v2_batch_use_resources_batch(batch,core::ptr::null(),0),NM_V2_OK);
            assert_eq!(nm_v2_batch_use_resources_batch(batch,list.as_ptr(),list.len() as u32),NM_V2_OK);
            assert_eq!((*batch).plan.lock().unwrap().op_count(),17*6);
        }
        nm_v2_batch_destroy(batch);
        nm_v2_device_destroy(dev);
    }

    #[test]
    fn private_color_targets_keep_their_layout_through_retirement() {
        for layout in [ImageLayout::Linear as u16, ImageLayout::Tiled6_3 as u16] {
            for fmt in [PixelFormat::Bgra8Unorm, PixelFormat::Rgba16Float, PixelFormat::R8Unorm] {
                let fmt=fmt as u16;
                let mut mock=backend_xnu_adreno::transport::MockXnuTransport::default();
                mock.params_flags &= !backend_xnu_adreno::abi::params_flags::OWNED_COHERENT;
                let dev=device_create_with_backend(XnuAdrenoBackend::new(mock,1).unwrap());
                let d=unsafe{&*dev};
                let kind=ResourceKind::Texture2D as u16;
                let shape=|w,h| {
                    if layout==ImageLayout::Linear as u16 {
                        let pitch=metal_plan::format_tight_row_bytes(fmt,w);
                        (pitch as u32,pitch*u64::from(h))
                    } else {
                        let tile=metal_plan::compute_tiled63_layout(w,h,fmt,1,1).unwrap();
                        (tile.pixel_pitch,tile.total_bo_bytes)
                    }
                };
                let make=|mask,extra| {
                    let (pitch,size)=shape(1024,512);
                    let mut info=NmV2ResourceInfo::default();
                    let mut access=0;
                    assert_eq!(nm_v2_resource_alloc_ex(dev,kind,size+extra,4096,fmt,layout,
                        1024,512,pitch,0,mask,&mut access,&mut info),NM_V2_OK);
                    assert_eq!(access,3);
                    let private=(mask==0x33 || mask==0x73) && extra==0;
                    assert_eq!(info.cpu_ptr.is_null(),private);
                    let token=token_from_raw(info.token_id,info.token_generation,info.token_kind,info.token_flags);
                    let g=d.inner.lock().unwrap();
                    assert_eq!(g.backend.hes_gpu_only(token),private);
                    if !private {
                        assert_eq!(g.registry.get_live(token).unwrap().logical_size_bytes,0);
                        assert_eq!(info.size_bytes,size+extra);
                    }
                    token
                };
                let src=make(0x33,0);
                let dst=make(3,0);
                let fallback=make(0x73,4096);
                let shared=make(0x43,0);
                for (w,h) in [(1024,512),(768,384),(1024,512)] {
                    let (pitch,len)=shape(w,h);
                    for token in [src,dst] {
                        assert_eq!(nm_v2_resource_redescribe_for_reuse(dev,token.id,token.generation,
                            token.kind,token.flags,len,layout,fmt,w,h,pitch,1),NM_V2_OK);
                        let g=d.inner.lock().unwrap();
                        assert!(g.registry.ubwc_flag_init_target(token.id).is_none());
                        assert_eq!(g.registry.get_live(token).unwrap().descriptor.layout,layout);
                    }
                    let mut batch=core::ptr::null_mut();
                    assert_eq!(nm_v2_batch_create(dev,&mut batch),NM_V2_OK);
                    assert_eq!(nm_v2_batch_blit_copy_texture(batch,src.id,src.generation,
                        src.kind,src.flags,dst.id,dst.generation,dst.kind,dst.flags,w,h),NM_V2_OK);
                    let mut fence=0;
                    assert_eq!(nm_v2_batch_commit(dev,batch,&mut fence),NM_V2_OK);
                    assert_eq!(nm_v2_wait_fence(dev,fence,1_000_000_000),NM_V2_OK);
                    nm_v2_batch_destroy(batch);
                    for token in [src,dst] {
                        let mut free=0;
                        assert_eq!(nm_v2_resource_try_retire_for_reuse(dev,token.id,token.generation,
                            token.kind,token.flags,&mut free),NM_V2_OK);
                        assert_eq!(free,1);
                    }
                }
                for t in [src,dst,fallback,shared] {
                    assert_eq!(nm_v2_resource_destroy(dev,t.id,t.generation,t.kind,t.flags),NM_V2_OK);
                }
                nm_v2_device_destroy(dev);
            }
        }
    }

    #[test]
    fn unmapped_color_rebind_never_remaps_and_preserves_first_gpu_use() {
        use backend_xnu_adreno::transport::MockXnuTransport;
        for (source,x) in [(ImageLayout::Linear,0),(ImageLayout::Tiled6_3,1),(ImageLayout::Ubwc4,2)] {
            let mut mock=MockXnuTransport::default();
            // All textures in this test exceed 4 MiB. Reject requests for
            // their tokens and CPU pointers even while submitting PM4.
            mock.deny_view_from=4<<20;
            let dev=device_create_with_backend(XnuAdrenoBackend::new(mock,1).unwrap());
            let d=unsafe {&*dev};
            let kind=ResourceKind::Texture2D as u16;
            let fmt=PixelFormat::Rgba16Float as u16;
            let ubwc=ImageLayout::Ubwc4 as u16;
            let tile=ImageLayout::Tiled6_3 as u16;
            let linear=ImageLayout::Linear as u16;
            let shape=|layout,w,h| {
                if layout==ubwc {
                    let u=metal_plan::compute_ubwc4_layout(w,h,fmt,1,1,1).unwrap();
                    (u.total_bo_bytes,u.pixel_pitch)
                } else if layout==tile {
                    let t=metal_plan::compute_tiled63_layout(w,h,fmt,1,1).unwrap();
                    (t.total_bo_bytes,t.pixel_pitch)
                } else {
                    let pitch=metal_plan::format_tight_row_bytes(fmt,w);
                    (pitch*u64::from(h),pitch as u32)
                }
            };
            let mut a=NmV2ResourceInfo::default();
            let (size,pitch)=shape(source as u16,1024,1024);
            let mask=if source as u16==ubwc {0xf3} else {0x73};
            assert_eq!(nm_v2_resource_alloc_ex(dev,kind,size,4096,fmt,source as u16,1024,1024,
                pitch,0,mask,core::ptr::null_mut(),&mut a),NM_V2_OK);
            assert!(a.cpu_ptr.is_null());
            let tok=token_from_raw(a.token_id,a.token_generation,a.token_kind,a.token_flags);
            let mut pin=metal_plan::ResourceLeaseSet::with_capacity(1,0);
            pin.add(tok,3);
            let mut old=source as u16;
            for dst in [ubwc,tile,linear,ubwc,linear,tile,ubwc,ubwc] {
                let (w,h)=(960,896);
                let (bytes,stride)=shape(dst,w,h);
                assert!(bytes>=(4<<20) && a.size_bytes>=(4<<20));
                let bind=|n,p,generation|nm_hes_rebind_private(dev,tok.id,generation,tok.kind,
                    tok.flags,n,dst,fmt,w,h,p,1);
                assert_ne!(bind(bytes,stride,tok.generation+1),NM_V2_OK);
                assert_ne!(bind(bytes+7,stride,tok.generation),NM_V2_OK);
                assert_ne!(bind(bytes,stride+1,tok.generation),NM_V2_OK);
                d.inner.lock().unwrap().registry.pin_prepared_leases(&pin);
                assert_ne!(bind(bytes,stride,tok.generation),NM_V2_OK);
                {
                    let mut g=d.inner.lock().unwrap();
                    assert!(g.registry.unpin_prepared_leases(&pin).is_empty());
                    assert_eq!(g.registry.get_live(tok).unwrap().descriptor.layout,old);
                }
                assert_eq!(bind(bytes,stride,tok.generation),NM_V2_OK,"from {x}, {old} -> {dst}");
                let g=d.inner.lock().unwrap();
                let r=g.registry.get_live(tok).unwrap();
                assert_eq!(r.descriptor.layout,dst);
                assert_eq!(r.descriptor.gpu_addr.va,a.gpu_va);
                assert_eq!(r.descriptor.gpu_addr.size_bytes,a.size_bytes);
                assert_eq!(r.logical_size_bytes,bytes);
                assert!(g.backend.hes_gpu_only(tok));
                assert_eq!(r.needs_ubwc_flag_init,dst==ubwc);
                assert_eq!(g.registry.ubwc_flag_init_target(tok.id).is_some(),dst==ubwc);
                drop(g);
                let mut batch=core::ptr::null_mut();
                assert_eq!(nm_v2_batch_create(dev,&mut batch),NM_V2_OK);
                let mut b=NmV2ResourceInfo::default();
                assert_eq!(nm_v2_resource_alloc_ex(dev,kind,bytes,4096,fmt,dst,w,h,stride,0,
                    if dst==ubwc {0xb3} else {0x33},core::ptr::null_mut(),&mut b),NM_V2_OK);
                assert_eq!(nm_v2_batch_blit_copy_texture(batch,tok.id,tok.generation,tok.kind,tok.flags,
                    b.token_id,b.token_generation,b.token_kind,b.token_flags,w,h),NM_V2_OK);
                if dst==ubwc && old==tile {
                    nm_v2_batch_destroy(batch);
                    assert!(d.inner.lock().unwrap().registry.ubwc_flag_init_target(tok.id).is_some());
                } else {
                    let mut fence=0;
                    let rc=nm_v2_batch_commit(dev,batch,&mut fence);
                    if rc!=NM_V2_OK {panic!("commit {old} -> {dst} ({rc}): {}",d.inner.lock().unwrap().last_error);}
                    assert_eq!(nm_v2_wait_fence(dev,fence,1_000_000_000),NM_V2_OK);
                    nm_v2_batch_destroy(batch);
                    assert!(d.inner.lock().unwrap().registry.ubwc_flag_init_target(tok.id).is_none());
                }
                assert_eq!(nm_v2_resource_destroy(dev,b.token_id,b.token_generation,b.token_kind,b.token_flags),NM_V2_OK);
                let mut free=0;
                assert_eq!(nm_v2_resource_try_retire_for_reuse(dev,tok.id,tok.generation,tok.kind,tok.flags,&mut free),NM_V2_OK);
                assert_eq!(free,1);
                assert_eq!(d.inner.lock().unwrap().backend.transport_mut().rejected_views,0);
                old=dst;
            }
            assert_eq!(nm_v2_resource_destroy(dev,tok.id,tok.generation,tok.kind,tok.flags),NM_V2_OK);
            nm_v2_device_destroy(dev);
        }
    }

    #[test]
    fn private_and_shared_first_use_retirement_and_retarget() {
        for fmt in [PixelFormat::Bgra8Unorm, PixelFormat::Rgba8Unorm, PixelFormat::Rgba16Float] {
            let fmt=fmt as u16;
            let mut mock = backend_xnu_adreno::transport::MockXnuTransport::default();
            mock.params_flags &= !backend_xnu_adreno::abi::params_flags::OWNED_COHERENT;
            let dev=device_create_with_backend(XnuAdrenoBackend::new(mock,1).unwrap());
            let d=unsafe{&*dev};
            let kind=ResourceKind::Texture2D as u16;
            let layout=ImageLayout::Ubwc4 as u16;
            let make=|w,h,mask| {
                let mut info=NmV2ResourceInfo::default();
                let u=metal_plan::compute_ubwc4_layout(w,h,fmt,1,1,1).unwrap();
                let mut access=0;
                assert_eq!(nm_v2_resource_alloc_ex(dev,kind,u.total_bo_bytes,4096,fmt,layout,w,h,
                    u.pixel_pitch,0,mask,&mut access,&mut info),NM_V2_OK);
                assert_eq!(access,3);
                assert_eq!(info.cpu_ptr.is_null(),mask==0x33 || mask==0x73 || mask==0xf3);
                info
            };
            let a=make(1024,1024,0xf3);
            let b=make(1024,1024,3);
            let tok=token_from_raw(a.token_id,a.token_generation,a.token_kind,a.token_flags);
            let initial=metal_plan::compute_ubwc4_layout(1024,1024,fmt,1,1,1).unwrap().total_bo_bytes;
            assert!(a.size_bytes>initial && a.size_bytes-initial<=initial/8);
            assert_eq!(b.size_bytes,initial);
            {
                let g=d.inner.lock().unwrap();
                let t=g.registry.get_live(tok).unwrap();
                assert_eq!(t.logical_size_bytes,initial);
                assert_eq!(t.descriptor.gpu_addr.size_bytes,a.size_bytes);
            }
            let submit=|w,h| {
                let b=make(w,h,3);
                let mut batch=core::ptr::null_mut();
                assert_eq!(nm_v2_batch_create(dev,&mut batch),NM_V2_OK);
                assert_eq!(nm_v2_batch_blit_copy_texture(batch,a.token_id,a.token_generation,
                    a.token_kind,a.token_flags,b.token_id,b.token_generation,b.token_kind,b.token_flags,w,h),NM_V2_OK);
                let mut fence=0;
                let rc=nm_v2_batch_commit(dev,batch,&mut fence);
                if rc!=NM_V2_OK {panic!("commit {} {}x{} fmt {}: {}",rc,w,h,fmt,d.inner.lock().unwrap().last_error);}
                assert_eq!(nm_v2_wait_fence(dev,fence,1_000_000_000),NM_V2_OK);
                nm_v2_batch_destroy(batch);
                assert_eq!(nm_v2_resource_destroy(dev,b.token_id,b.token_generation,b.token_kind,b.token_flags),NM_V2_OK);
                let mut free=0;
                assert_eq!(nm_v2_resource_try_retire_for_reuse(dev,tok.id,tok.generation,tok.kind,tok.flags,&mut free),NM_V2_OK);
                assert_eq!(free,1);
            };
            let target=|w,h| {
                let g=d.inner.lock().unwrap();
                let u=metal_plan::compute_ubwc4_layout(w,h,fmt,1,1,1).unwrap();
                let t=g.registry.ubwc_flag_init_target(tok.id).unwrap();
                assert_eq!(t.owner_token,tok);
                assert_eq!(t.flag_bytes,u.flag_total_bytes);
                assert!(t.can_clear_color);
                assert!(g.backend.hes_gpu_only(tok));
                assert!(g.registry.ubwc_flag_init_target(b.token_id).is_none());
            };
            target(1024,1024);
            submit(1024,1024);
            assert!(d.inner.lock().unwrap().registry.ubwc_flag_init_target(tok.id).is_none());
            for (w,h) in [(1024,1056),(1024,512),(768,512),(1024,1024)] {
                let u=metal_plan::compute_ubwc4_layout(w,h,fmt,1,1,1).unwrap();
                if h>1024 { assert!(u.total_bo_bytes>initial && u.total_bo_bytes<=a.size_bytes); }
                let redescribe=|bytes|nm_v2_resource_redescribe_for_reuse(dev,tok.id,tok.generation,tok.kind,
                    tok.flags,bytes,layout,fmt,w,h,u.pixel_pitch,1);
                assert_ne!(redescribe(a.size_bytes+4096),NM_V2_OK);
                assert_eq!(redescribe(u.total_bo_bytes),NM_V2_OK);
                let reset=|g,pitch,ptr|nm_hes_reset_ubwc_flags(dev,tok.id,g,tok.kind,tok.flags,w,h,fmt,1,pitch,ptr,0,0);
                assert_ne!(reset(tok.generation+1,u.pixel_pitch,0),NM_V2_OK);
                assert_ne!(reset(tok.generation,u.pixel_pitch+1,0),NM_V2_OK);
                assert_ne!(reset(tok.generation,u.pixel_pitch,1),NM_V2_OK);
                assert_eq!(reset(tok.generation,u.pixel_pitch,0),NM_V2_OK);
                target(w,h);
                if w!=1024 || h!=1024 {
                    // Cancel a recorded first use. It must not consume the init.
                    let mut cancelled=core::ptr::null_mut();
                    assert_eq!(nm_v2_batch_create(dev,&mut cancelled),NM_V2_OK);
                    assert_eq!(nm_v2_batch_blit_copy_texture(cancelled,a.token_id,a.token_generation,
                        a.token_kind,a.token_flags,b.token_id,b.token_generation,b.token_kind,b.token_flags,w,h),NM_V2_OK);
                    nm_v2_batch_destroy(cancelled);
                    target(w,h);
                }
                submit(w,h);
                assert!(d.inner.lock().unwrap().registry.ubwc_flag_init_target(tok.id).is_none());
            }
            for x in [a,b] {
                assert_eq!(nm_v2_resource_destroy(dev,x.token_id,x.token_generation,x.token_kind,x.token_flags),NM_V2_OK);
            }
            nm_v2_device_destroy(dev);
        }
    }
}
