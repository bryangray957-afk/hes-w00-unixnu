// Work and CA data arrive as one complete, fixed-size note. The ObjC block
// holds the same backend box as the texture clients throughout this call.
// Process-local totals. Only the render server sends these, on existing
// work-only notes. No IOConnect, lock or BO lookup in the counters.
static HES_UBWC_TOTALS: [std::sync::atomic::AtomicU32;4] =
    [const { std::sync::atomic::AtomicU32::new(0) };4];
fn hes_ubwc_note(i:usize) {
    HES_UBWC_TOTALS[i].fetch_add(1,std::sync::atomic::Ordering::Relaxed);
}
static HES_REBINDS: [std::sync::atomic::AtomicU32;2] =
    [const { std::sync::atomic::AtomicU32::new(0) };2];
fn hes_reuse_note(switched:bool,changed:bool) {
    if changed {HES_REBINDS[usize::from(switched)].fetch_add(1,std::sync::atomic::Ordering::Relaxed);}
}
fn hes_ubwc_pack<const N:usize>(words:&mut [u32],values:[u32;N]) {
    for (i,x) in values.into_iter().enumerate() {
        words[2*i]=(x&511)|(((x>>9)&511)<<16);
        words[2*i+1]=((x>>18)&511)|((x>>27)<<16);
    }
}
#[unsafe(no_mangle)]
pub extern "C" fn nm_hes_desktop_note(dev:*mut NmV2Device, ca:*const u16, work:*const u16) {
    #[cfg(all(any(target_os="macos",target_os="ios"),not(test),not(feature="host-mock")))]
    {
        if dev.is_null() || (ca.is_null() && work.is_null()) { return; }
        let d=unsafe { &*dev };
        let Some((connect,selector))=d.wait_fence_handle else {return};
        use backend_xnu_adreno::abi::{method,NATIVE_ADRENO_NOTE_WORDS,NativeAdrenoAbiNote};
        let mut note=NativeAdrenoAbiNote{kind:0x48455331,count:20,words:[0;NATIVE_ADRENO_NOTE_WORDS]};
        let mut flags=0;
        for (src,off,n,flag) in [(ca,0usize,44usize,2u32),(work,29,15,13)] {
            if src.is_null(){ continue; }
            let samples=unsafe { core::slice::from_raw_parts(src,n) };
            for (i,&x) in samples.iter().enumerate(){
                if x>511 {return;}
                // Keep the legacy offsets for CA, work and flags. Extended
                // drain/wake/map counters occupy halfwords 44..58. The
                // last slot is for compact tiles. Bit 3 selects route metrics.
                let j=if flag==13 && i==14 {59} else if flag==2 && i>=29 {i+15}
                      else {off+i+usize::from(off+i>=39)};
                note.words[j/2]|=u32::from(x)<<(16*(j%2));
            }
            flags|=flag;
        }
        if flags==13 {
            use std::sync::atomic::{AtomicU32,Ordering::Relaxed};
            static STEP:AtomicU32=AtomicU32::new(0);
            if STEP.fetch_add(1,Relaxed)&3==0 {
                hes_ubwc_pack::<4>(&mut note.words, std::array::from_fn(|i|HES_UBWC_TOTALS[i].load(Relaxed)));
                hes_ubwc_pack::<2>(&mut note.words[8..], std::array::from_fn(|i|HES_REBINDS[i].load(Relaxed)));
                flags|=32;
            }
        }
        note.count=30;
        note.words[19]|=flags<<16;
        const _:()=assert!(core::mem::size_of::<NativeAdrenoAbiNote>()==128);
        let bytes=unsafe {core::slice::from_raw_parts(
            (&note as *const NativeAdrenoAbiNote).cast::<u8>(),128
        )};
        let _=backend_xnu_adreno::transport::iokit::call_tunnel_raw(
            connect,selector,method::NOTE,bytes,&mut []);
    }
    #[cfg(any(not(any(target_os="macos",target_os="ios")),test,feature="host-mock"))]
    let _=(dev,ca,work);
}
