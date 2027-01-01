"""Stage v28 in a temporary HES renderer. Keep stock Metal and v27 intact."""
from hes_baldur import OBJC, ROOT, replace

STAMP='a840-checked-ubwc-reset-v1'
SWITCH='HES_DISABLE_SINGLE_RESET'


def reset(src, mm):
    # Only a retired, privately owned allocation can reach this call. The
    # caller already zeroed its entire declared layout before taking the
    # device lock. Check the *backend's* live mapping and layout before
    # eliding the second pixel clear. Keep flags, clean and dirty tracking.
    backend=src/'rust/backend-xnu-adreno/src/lib.rs'
    text=backend.read_text()
    i=text.index('    pub fn reset_ubwc_flag_plane(')
    j=text.index('\n    }',i)+6
    old=text[i:j]
    prefix=old[:old.index('        let bo =')]
    wrapper=prefix+'''        self.hes_reset_ubwc_flag_plane(token, width, height, pixel_format,
                                       sample_count, stride_bytes, None)
    }

'''
    fn=replace(old,'pub fn reset_ubwc_flag_plane(', 'pub fn hes_reset_ubwc_flag_plane(')
    fn=replace(fn,'        stride_bytes: u32,','''        stride_bytes: u32,
        cleared: Option<(usize, u64, u64)>,''')
    fn=replace(fn,'        if !ptr.is_null() && flag_len > 0 {','''        if let Some((base, bytes, flags)) = cleared {
            if base == 0 || base != ptr as usize || total_len as u64 != bytes ||
                flags == 0 || flag_len as u64 != flags || flag_len >= total_len {
                return Err(XnuAdrenoError::InvalidArgument("HES UBWC clear layout"));
            }
        }
        if !ptr.is_null() && flag_len > 0 {''')
    fn=replace(fn,'                if total_len > flag_len {',
               '                if cleared.is_none() && total_len > flag_len {')
    for check in ('bo.is_imported','u.pixel_pitch == stride_bytes','bo.size_bytes >= u.total_bo_bytes',
                  'core::ptr::write_bytes(ptr.add(flag_len), 0, total_len - flag_len);',
                  'arm64_clean_dcache_range(ptr, total_len);'):
        if check not in fn:
            raise ValueError('review staged UBWC reset contract')
    backend.write_text(text[:i]+wrapper+fn+text[j:])

    ffi=src/'rust/native-metal-v2-ffi/src/lib.rs'
    text=ffi.read_text()
    i=text.index('pub extern "C" fn nm_v2_resource_reset_ubwc_flags(')
    j=text.index('\n}',i)+2
    old=text[i:j]
    wrapper=old[:old.index('    guard_ffi')]+'''    nm_hes_reset_ubwc_flags(dev, token_id, token_gen, token_kind, token_flags,
                            width, height, pixel_format, sample_count, stride_bytes, 0, 0, 0)
}

#[unsafe(no_mangle)]
'''
    fn=replace(old,'fn nm_v2_resource_reset_ubwc_flags(', 'fn nm_hes_reset_ubwc_flags(')
    fn=replace(fn,'    stride_bytes: u32,','''    stride_bytes: u32,
    base: usize,
    bytes: u64,
    flags: u64,''')
    fn=replace(fn,'        if let Err(e) = g.backend.reset_ubwc_flag_plane(','''        let cleared = if bytes != 0 || base != 0 || flags != 0 {
            if root_tok != tok { return NM_V2_ERR_INVALID_ARG; }
            Some((base, bytes, flags))
        } else { None };
        if let Err(e) = g.backend.hes_reset_ubwc_flag_plane(''')
    fn=replace(fn,'            stride_bytes,','            stride_bytes,\n            cleared,')
    ffi.write_text(text[:i]+wrapper+fn+text[j:])
    header=(src/OBJC).with_name('NativeMetalV2FFI.h')
    text=header.read_text()
    a=text.index('int32_t nm_v2_resource_reset_ubwc_flags(')
    b=text.index(');',a)
    new=replace(text[a:b],'nm_v2_resource_reset_ubwc_flags','nm_hes_reset_ubwc_flags')
    header.write_text(text[:b+2]+'\n'+new+', uintptr_t, uint64_t, uint64_t);'+text[b+2:])

    a=mm.index('            // Zero backing pixels before resetting UBWC')
    b=mm.index('                gotBo = YES;',a)
    old=mm[a:b]
    if old.count('memset(')!=1 or old.count('nm_v2_resource_reset_ubwc_flags(')!=1:
        raise ValueError('review pooled texture reinitialization')
    return mm[:a]+'''            // Do the pixel clear outside the device mutex. The backend
            // checks the exact mapping, byte count and flag plane. A
            // mismatch discards the retired BO and takes the fresh path.
            HesCaScope hsReset(HesCaCost::Reset);
            static const bool hsSingle = []() {
                const char *e = getenv("HES_DISABLE_SINGLE_RESET");
                return !(e && *e && *e != '0');
            }();
            const uint64_t hsBytes = info.size_bytes && info.size_bytes < ubwc.total_bo_bytes
                ? info.size_bytes : ubwc.total_bo_bytes;
            const bool hsExact = hsSingle && info.cpu_ptr && info.size_bytes >= hsBytes &&
                hsBytes == ubwc.total_bo_bytes && ubwc.flag_total_bytes &&
                ubwc.flag_total_bytes < hsBytes && nm_v2_is_a840_chip(chipId);
            if (info.cpu_ptr) memset(info.cpu_ptr, 0, (size_t)hsBytes);
            if (nm_hes_reset_ubwc_flags(st->_dev, info.token_id, info.token_generation,
                                        info.token_kind, info.token_flags,
                                        (uint32_t)desc.width, (uint32_t)desc.height, fmt,
                                        (uint32_t)sampleCount, ubwc.pixel_pitch,
                                        hsExact ? (uintptr_t)info.cpu_ptr : 0,
                                        hsExact ? hsBytes : 0,
                                        hsExact ? ubwc.flag_total_bytes : 0) == NM_V2_OK) {
                if (hsExact && hesCa) hesCa->saved(hsBytes - ubwc.flag_total_bytes);
'''+mm[b:]


def timing(mm):
    a=mm.index('static HesWindowSubmit hesWindowSubmit;')+len('static HesWindowSubmit hesWindowSubmit;')
    b=mm.index('static std::atomic<bool> gNmWsFinishHooked',a)
    header=(ROOT/'hes/gpu/HesCaCost.h').read_text().replace('#pragma once','')
    mm=mm[:a]+'\n'+header+'''
static HesCaCost hesUpdateCost;
static HesCaReport hesUpdateTime;
'''+mm[b:]
    mm=replace(mm,'                if (pthread_main_np()) hesWindowSubmit.begin(nowNs, !software);',
               '''                if (pthread_main_np()) {
                    hesWindowSubmit.begin(nowNs, !software);
                    hesCa = nullptr;
                    if (hesWindowSubmit.active) {
                        hesUpdateCost.start(clock_gettime_nsec_np(CLOCK_THREAD_CPUTIME_ID));
                        hesCa = &hesUpdateCost;
                    }
                }''')
    mm=replace(mm,'                if (mainUpdate) hesWindowSubmit.close();',
               '''                if (mainUpdate) {
                    hesWindowSubmit.close();
                    hesCa = nullptr;
                }
                const auto hsCpu = hsStart ? clock_gettime_nsec_np(CLOCK_THREAD_CPUTIME_ID) : 0;
                const auto hsCost = hsStart ? hesUpdateCost : HesCaCost{};''')
    mm=replace(mm,'hesUpdateTime.finish(hsStart, hsDrain, hsPosted, clock_gettime_nsec_np(CLOCK_UPTIME_RAW));',
               'hesUpdateTime.finish(hsStart, hsDrain, hsPosted, clock_gettime_nsec_np(CLOCK_UPTIME_RAW), hsCpu, hsCost);')
    mm=replace(mm,'const uint64_t slow = hesUpdateTime.pending.exchange(0, std::memory_order_acquire);',
               'const auto slow = hesUpdateTime.take();')
    mm=replace(mm,'if (slow && HesUpdateTime::fresh(slow,','if (HesCaReport::fresh(slow,')
    mm=replace(mm,'''                            for (unsigned i=0;i<6;++i)
                                nm_hes_stage(port, uint16_t(0x1000 + (i << 9) + ((slow >> (9*i)) & 511)));''',
               '''                            for (unsigned i=0;i<16;++i)
                                nm_hes_stage(port, uint16_t(0x1000 + (i << 9) + slow.words[i]));''')
    # Match upstream's CPU profile boundaries. No callbacks, logging, or
    # clock syscalls at texture/buffer/state binds inside the inner draw loop.
    for label,names in (
            ('Resource','NewBuf NewTex NewTexView HeapTex'), ('Import','NewTexIOS'),
            ('Pipeline','NewPSO'), ('Encode','RenderEnc BlitEnc CompEnc Draw EndEnc'),
            ('Submit','Commit'), ('Wait','WaitSched WaitComp')):
        for name in names.split():
            anchor='    NM_CPUPROF_SCOPE(kNmProf'+name+');'
            mm=replace(mm,anchor,anchor+'\n    HesCaScope hsApi(HesCaCost::'+label+');')
    old='- (id<MTLCommandBuffer>)commandBuffer {'
    mm=replace(mm,old,old+'\n    HesCaScope hsCreate(HesCaCost::Resource);')
    anchor='    [self _waitForActiveEncodersBeforeCommit];'
    mm=replace(mm,anchor,'    HesCaScope hsCommit(HesCaCost::Submit);\n'+anchor,2)
    anchor='- (BOOL)commitAndWaitUntilSubmitted {'
    mm=replace(mm,anchor,anchor+'\n    if (hesCa) hesCa->calls |= 32;')
    anchor='                    // First successful offload and sparse milestones only.'
    mm=replace(mm,anchor,'                    if (hesCa) hesCa->calls |= 64;\n'+anchor)
    anchor='hesWaitForSubmit:\n    if (!_submitDoneAtomic.load(std::memory_order_acquire)) {'
    mm=replace(mm,anchor,anchor+'''
        HesCaScope hsBlock(HesCaCost::Wait);
        if (hesCa) hesCa->calls |= 128;''')
    anchor='                    _error != nil);\n            }\n            if (canAsync)'
    mm=replace(mm,anchor,'''                    _error != nil);
                if (!canAsync && hesCa) hesCa->calls |= 256;
            }
            if (canAsync)''')
    return mm


def adapt(src):
    if not (src/'.hes-baldur-rev').is_file() or (src/'.git').exists():
        raise ValueError('expected isolated A840 stage')
    path=src/OBJC
    mm=path.read_text()
    if 'static HesUpdateTime hesUpdateTime;' not in mm:
        raise ValueError('need the v27 update hook')
    path.write_text(timing(reset(src,mm)))
