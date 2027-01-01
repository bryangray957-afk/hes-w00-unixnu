"""Probe v28's actual staged Rust backend using its memory-backed transport."""
from pathlib import Path
import os
import shutil
import subprocess
import tempfile
import hes_metal
import hes_metal_reset as v28

probe=r'''
    #[test]
    fn hes_checked_clear_matches_full_reset() {
        for (w,h,fmt) in [
            (256,256,PixelFormat::Bgra8Unorm), (415,321,PixelFormat::Rgba8Unorm),
            (2304,1440,PixelFormat::Rgba16Float), (1440,2304,PixelFormat::Rgba16Float)
        ] {
            let mut backend = XnuAdrenoBackend::new(MockXnuTransport::default(),1).unwrap();
            let u = metal_plan::compute_ubwc4_layout(w,h,fmt as u16,1,1,1).unwrap();
            let req = ResourceAllocRequest {
                kind: ResourceKind::Texture2D as u16, size_bytes: u.total_bo_bytes + 4096,
                align_bytes: 4096, pixel_format: fmt as u16, layout: ImageLayout::Ubwc4 as u16,
                width:w, height:h, stride_bytes:u.pixel_pitch,
                visibility:NmVisibilityContract {
                    coherency_mode:CoherencyMode::OwnedCoherent as u32, cpu_access_mask:3,
                    gpu_access_mask:3, capability_flags:0
                }, external_handle:None
            };
            let bo=backend.allocate_or_import(&req).unwrap();
            let (ptr,len)=backend.bo_cpu_ptr(bo.token).unwrap();
            let (bytes,flags)=(u.total_bo_bytes,u.flag_total_bytes);
            assert!(bytes<=(len as u64)-4096 && bytes>flags && flags>0);
            let logical=bytes as usize;
            unsafe { core::ptr::write_bytes(ptr,0x5a,len); }
            backend.reset_ubwc_flag_plane(bo.token,w,h,fmt as u16,1,u.pixel_pitch).unwrap();
            let original=unsafe { core::slice::from_raw_parts(ptr,len).to_vec() };
            assert!(original[..flags as usize].iter().all(|&b|b==metal_plan::ADRENO740_UBWC_UNCOMPRESSED_BYTE));
            assert!(original[flags as usize..logical].iter().all(|&b|b==0));
            assert!(original[logical..].iter().all(|&b|b==0x5a));
            unsafe { core::ptr::write_bytes(ptr,0,logical); }
            for bad in [(ptr as usize+1,bytes,flags),(ptr as usize,bytes-1,flags),
                        (ptr as usize,bytes,flags-1),(0,bytes,flags)] {
                assert!(backend.hes_reset_ubwc_flag_plane(bo.token,w,h,fmt as u16,1,
                                                         u.pixel_pitch,Some(bad)).is_err());
            }
            assert_eq!(unsafe{*ptr},0);
            backend.hes_reset_ubwc_flag_plane(bo.token,w,h,fmt as u16,1,u.pixel_pitch,
                                               Some((ptr as usize,bytes,flags))).unwrap();
            assert!(unsafe { core::slice::from_raw_parts(ptr,len) } == original.as_slice());
            eprintln!("{}x{} fmt={} pixel bytes cleared once: {}",w,h,fmt as u16,bytes-flags);
            backend.free_bo(bo.token).unwrap();
        }
    }

'''
with tempfile.TemporaryDirectory(prefix='hes-reset-') as td:
    work=Path(td)
    src=hes_metal.stage(work,baldur=True,gmem=True,desktop=True,packets=True)
    mm=v28.reset(src,(src/v28.OBJC).read_text())
    start=mm.index('HesCaScope hsReset')
    path=mm[start:mm.index('if (!gotBo)',start)]
    assert path.count('memset(')==1 and path.index('memset(')<path.index('nm_hes_reset_ubwc_flags(')
    assert 'nm_v2_resource_destroy(' in path and 'info = NmV2ResourceInfo{};' in path
    backend=src/'rust/backend-xnu-adreno/src/lib.rs'
    text=backend.read_text()
    key='    #[test]\n    fn reset_ubwc_flag_plane_zeroes_pixel_area_like_fresh_bo()'
    assert text.count(key)==1
    backend.write_text(text.replace(key,probe+key))
    env=dict(os.environ,CARGO_TARGET_DIR=str(work/'test'),CARGO_INCREMENTAL='0',CARGO_PROFILE_TEST_DEBUG='0')
    cargo=shutil.which('cargo') or str(Path.home()/'.cargo/bin/cargo')
    subprocess.run([cargo,'test','-q','--offline','-p','backend-xnu-adreno','hes_checked_clear','--','--nocapture'],
                   cwd=src,env=env,check=True)
