"""Run the actual staged backend against WC, cacheable and old-kernel views."""
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

import hes_metal
import hes_metal_reset
import hes_metal_wc
import hes_metal_ready

root=hes_metal.ROOT
sys.path.insert(0,str(root/'hes/gpu'))
import owned_wc

tests=r'''
    #[test]
    fn hes_wc_negotiation_fail_closed() {
        let mut req = NativeAdrenoAbiBoMap {
            iova: 0x180000, permissions: 3, shareability: 2, ..Default::default()
        };
        for scenario in 0..8 {
            let mut rep = NativeAdrenoAbiBoMapReply::default();
            let mut calls = Vec::new();
            req.writeback=u32::from(scenario==6);
            let (result, verified) = hes_map_texture(scenario!=7, &mut req, &mut rep, |r, out| {
                calls.push(r.reserved);
                if r.reserved == HES_OWNED_WC_MAP && (1..=3).contains(&scenario) {
                    return Err(XnuAdrenoError::IoKitError { method: method::BO_MAP,
                        status: [0,0xe000_02c2u32,0xe000_02c7,0xe000_02bd][scenario] as i32 });
                }
                out.iova=r.iova+u64::from(scenario==4);
                Ok(if scenario==5 { 0 } else { 8 })
            });
            assert_eq!(result.is_err(),scenario==3);
            assert_eq!(verified,scenario==0);
            assert_eq!(req.reserved,0);
            if scenario==1 || scenario==2 { assert_eq!(calls,[HES_OWNED_WC_MAP,0]); }
            else if scenario>=6 { assert_eq!(calls,[0]); }
            else { assert_eq!(calls,[HES_OWNED_WC_MAP]); }
        }
    }

    #[test]
    fn hes_wc_recycled_texture_keeps_visibility_and_layout() {
        let fmt = PixelFormat::Rgba16Float as u16;
        let (w,h)=(2304,1440);
        let u = metal_plan::compute_ubwc4_layout(w,h,fmt,1,1,1).unwrap();
        for mode in 0..4 {
            let mut mock=MockXnuTransport::default();
            mock.params_flags &= !params_flags::OWNED_COHERENT;
            if mode!=0 { mock.params_flags |= 0x40000000; }
            if mode==3 { mock.params_flags |= 0x20000000; }
            let mut b=XnuAdrenoBackend::new(mock,1).unwrap();
            b.is_ws_process=mode!=1;
            let req=ResourceAllocRequest {
                kind: ResourceKind::Texture2D as u16, size_bytes:u.total_bo_bytes,align_bytes:4096,
                pixel_format:fmt, layout:ImageLayout::Ubwc4 as u16, width:w,height:h,stride_bytes:u.pixel_pitch,
                visibility:NmVisibilityContract {
                    coherency_mode:CoherencyMode::OwnedCoherent as u32,cpu_access_mask:3,
                    gpu_access_mask:3,capability_flags:0
                },external_handle:None
            };
            for bad in [ResourceAllocRequest{size_bytes:512,..req},
                        ResourceAllocRequest{external_handle:Some(1),..req},
                        ResourceAllocRequest{kind:ResourceKind::Buffer as u16,..req}] {
                assert!(!hes_try_wc(true,0x40000000,&bad));
            }
            let desc=b.allocate_or_import(&req).unwrap();
            let tok=desc.token;
            assert!(!b.owned_is_coherent());
            assert_eq!(b.bos[&tok.id].hes_checked_wc,mode==3);
            assert_ne!(desc.visibility.capability_flags & visibility_flags::REQUIRES_CPU_CLEAN_BEFORE_GPU,0);
            let (ptr,n)=b.bo_cpu_ptr(tok).unwrap();
            let (bytes,flags)=(u.total_bo_bytes,u.flag_total_bytes);
            assert!(n>=bytes as usize);
            assert_eq!(b.hes_can_prepare_texture(tok,ptr as usize,bytes),mode==3);
            assert!(!b.hes_can_prepare_texture(tok,ptr as usize+4096,bytes));
            assert!(!b.hes_can_prepare_texture(tok,ptr as usize,bytes-4096));
            assert!(!b.hes_can_prepare_texture(tok,ptr as usize,bytes+4096));
            assert!(!b.hes_can_prepare_texture(NmResourceToken{generation:tok.generation+1,..tok},ptr as usize,bytes));
            let before=b.cpu_clean_count;
            unsafe{ core::ptr::write_bytes(ptr,0,bytes as usize); }
            b.hes_reset_ubwc_flag_plane(tok,w,h,fmt,1,u.pixel_pitch,Some((ptr as usize,bytes,flags))).unwrap();
            b.make_gpu_visible(tok).unwrap();
            assert_eq!(b.cpu_clean_count-before,if mode==3 {0} else {2});
            assert_eq!(b.take_cpu_invalidate_range(tok).unwrap().is_none(),mode==3);
            let data=unsafe{core::slice::from_raw_parts(ptr,bytes as usize)};
            assert!(data[..flags as usize].iter().all(|v|*v==0xff));
            assert!(data[flags as usize..].iter().all(|v|*v==0));
            b.free_bo(tok).unwrap();
            assert!(!b.hes_can_prepare_texture(tok,ptr as usize,bytes));
            assert!(b.make_gpu_visible(tok).is_err());
        }
    }
'''

with tempfile.TemporaryDirectory(prefix='hes-wc-') as td:
    work=Path(td)
    src=hes_metal.stage(work,baldur=True,gmem=True,desktop=True,packets=True)
    hes_metal_reset.reset(src,(src/hes_metal_reset.OBJC).read_text())
    backend=src/'rust/backend-xnu-adreno/src/lib.rs'
    hes_metal_ready.verify_owner(src)
    text=hes_metal_wc.backend(backend.read_text())
    check='    #[test]\n    fn reset_ubwc_flag_plane_zeroes_pixel_area_like_fresh_bo()'
    assert text.count(check)==1 and owned_wc.FLAG in text
    backend.write_text(text.replace(check,tests+check))
    transport=backend.with_name('transport.rs')
    test_src=transport.read_text()
    anchor='                if req.reserved != 0 && !require_uncached {'
    assert test_src.count(anchor)==1
    transport.write_text(test_src.replace(anchor,'''                if req.reserved==crate::HES_OWNED_WC_MAP && self.params_flags & 0x20000000 != 0 {
                    assert!(imp_ptr.is_none() && req.writeback==0 && req.shareability==2);
                    req.reserved=0;
                }
''' + anchor))
    env=dict(os.environ,CARGO_TARGET_DIR=str(work/'test'),CARGO_INCREMENTAL='0',CARGO_PROFILE_TEST_DEBUG='0')
    cargo=shutil.which('cargo') or str(Path.home()/'.cargo/bin/cargo')
    subprocess.run([cargo,'test','--offline','-q','-p','backend-xnu-adreno','--lib'],
                   cwd=src,env=env,check=True)
