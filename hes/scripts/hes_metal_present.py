"""Ordered A840 drawable presentation on the single-context daily renderer."""
import subprocess

from hes_baldur import OBJC, ROOT, replace
from hes_metal_submit import REV

FFI='rust/native-metal-v2-ffi/src/lib.rs'
API='objc/NativeAdrenoMetalV2/NativeMetalV2FFI.h'
STAMP='a840-ordered-drawable-v1'


def adapt(src):
    """Reuse the native present FIFO and token collision checks without retiring early."""
    if not (src/'.hes-baldur-rev').is_file() or (src/'.git').exists():
        raise ValueError('expected private A840 stage')
    file=src/OBJC
    mm=file.read_text()
    if 'hesWindowSubmit.inside(nowNs)' not in mm or 'candTokens.size() > 3u' not in mm:
        raise ValueError('review single-context submit and drawable limits')
    # NativeMetal main reads the same immutable RO status page. Reject an
    # absent or torn snapshot here: zero is a valid single-ring flags word.
    upstream=subprocess.check_output(['git','-C',ROOT/'NativeMetal','show',REV+':'+FFI],text=True)
    begin=upstream.index('#[unsafe(no_mangle)]\npub extern "C" fn nm_v2_device_status_flags(')
    end=upstream.index('\n}',begin)+2
    peek=upstream[begin:end]
    peek=replace(peek,'nm_v2_device_status_flags(dev: *mut NmV2Device)',
                      'nm_hes_pending_drawable(dev: *mut NmV2Device, fence: u64)')
    peek=replace(peek,'(flags, _, _, _)','(flags, submitted, retired, _)')
    peek=replace(peek,'                return flags;', '''                // Accept only the ordered ring, healthy status and the exact
                // submitted fence in the current unretired three-job interval.
                // Reject wrap, reset, preemption and future unknown flags.
                return u32::from((flags & !1u32) == 0 && submitted >= retired
                    && submitted - retired <= 3 && u64::from(retired) < fence
                    && fence <= u64::from(submitted));''')
    ffi=src/FFI
    anchor='/// Queries `Adreno740` kernel `NativeAdrenoParamsMemoryPressure`'
    ffi.write_text(replace(ffi.read_text(),anchor,peek+'\n\n'+anchor))
    api=src/API
    anchor='int32_t nm_v2_device_trim_on_pressure('
    api.write_text(replace(api.read_text(),anchor,
        'uint32_t nm_hes_pending_drawable(NmV2Device *dev, uint64_t fence);\n'+anchor))
    # Cache the same upstream opt-outs once. Keep the explicit on/off
    # choices and the upstream path for other chips completely separate.
    anchor='    const BOOL sScheduledPresentEnabled = nm_v2_scheduled_present_enabled(nm_v2_state_chip_id(st));'
    mm=replace(mm,anchor,'''    BOOL sScheduledPresentEnabled = nm_v2_scheduled_present_enabled(nm_v2_state_chip_id(st));
#if defined(NM_HES_A840_ONLY) && defined(__APPLE__) && !defined(NM_V2_HOST_TEST)
    static const bool hesAllowPresent = [] {
        const char *off = getenv("HES_DISABLE_ORDERED_PRESENT");
        return (!off || off[0] != '1') && nm_v2_scheduled_present_env_override() < 0;
    }();
    bool hesOrdered = false;
    if (hesAllowPresent && !sScheduledPresentEnabled && tailCommitOk && !needSyncRetire &&
        hasAnyPresent && submittedFence && st && st->_dev && st->_presentQueue &&
        nm_v2_state_chip_id(st) == NM_ADRENO840_CHIP_ID && !nm_v2_is_window_server_proc() &&
        !nm_v2_is_replayd_proc() && !st->_pendingDeferredPresents.load(std::memory_order_acquire)) {
        NMV2_LOCK(self) {
            NMV2PendingPresent *p = _presentedDrawables.count == 1 ? _presentedDrawables.firstObject : nil;
            NMV2Texture *t = p ? p->_texture : nil;
            if (p && p->_drawable && p->_mode == kNMV2PresentNow && t &&
                t->_res.token_id && t->_iosurface && t->_iosurfaceRoot && !t->_iosurfaceShadowRoot &&
                !t->_parentTexture && !t->_parentBuffer && !t->_nonNativeScanout &&
                !t->_wsUbwcCandidate && t->_layout == NM_LAYOUT_LINEAR &&
                !_error && !_hasDirectCaptureWrite && !_hasEventWaits &&
                !_pendingEventWaits.count && !_pendingEventSignals.count &&
                !_curBatchShadowSyncs.count && !_committedShadowWriteRoots.count && !_segments.count &&
                nm_hes_pending_drawable(st->_dev, submittedFence)) {
                hesOrdered = true;
                sScheduledPresentEnabled = YES;
            }
        }
    }
#endif''')
    anchor='''        if (schedPresents.count > 0) {
            hasAnyPresent = NO;'''
    mm=replace(mm,anchor,anchor+'''
#if defined(NM_HES_A840_ONLY) && defined(__APPLE__) && !defined(NM_V2_HOST_TEST)
            if (hesOrdered) {
                static std::atomic<uint32_t> orderedCount{0};
                const unsigned n = orderedCount.fetch_add(1, std::memory_order_relaxed) + 1u;
                if (n == 1u || n == 64u || n == 512u)
                    nm_hes_stage(st->_acceleratorPort, (uint16_t)(0x6a00u | __builtin_ctz(n)));
            }
#endif''')
    file.write_text(mm)


def composer(src):
    """Take main's WindowServer capture distinction without changing fence retirement."""
    if not (src/'.hes-baldur-rev').is_file() or (src/'.git').exists():
        raise ValueError('expected private A840 stage')
    target=src/OBJC
    text=target.read_text()
    if 'HES_DISABLE_ORDERED_PRESENT' not in text or 'hesWindowSubmit.close();' not in text:
        raise ValueError('need the ordered ring and the finish drain')
    main=subprocess.check_output(['git','-C',ROOT/'NativeMetal','show',REV+':'+OBJC],text=True)
    begin=main.index('static inline BOOL nm_v2_is_ws_in_external_update(void) {')
    helper=main[begin:main.index('\n}',begin)+2]
    helper=replace(helper,'return (nowNs >= startNs &&',
                          'return (hesWindowSubmit.inside(nowNs) && nowNs >= startNs &&')
    start='static inline BOOL nm_v2_is_ws_linear_iosurface_write('
    pos=main.index(start)
    donor=main[pos:main.index('\n}',pos)+2]
    checks=['isWs && nm_v2_is_ws_in_external_update()', 'isWs && IOSurfaceIsInUse(base->_iosurface)']
    for check in checks:
        if 'if ('+check+') return NO;' not in donor:
            raise ValueError('review NativeMetal capture criteria')
    pos=text.index(start)
    original=text[pos:text.index('\n}',pos)+2]
    # Count only previously synchronous, linear writes. Keep replayd, shadow
    # paths and IPC captures on their original schedule. No IPC while encoding.
    code=replace(original,'    if (__builtin_expect(!nm_v2_is_window_server_proc() &&',
        '''    const BOOL isWs = nm_v2_is_window_server_proc();
    if (__builtin_expect(!isWs &&''')
    code=replace(code,'    return YES;',r'''    static const bool disabled = []() {
        const char *e = getenv("HES_DISABLE_WS_FENCE_OVERLAP");
        return e && e[0] != '\0' && e[0] != '0';
    }();
    if (isWs && !disabled) {
        unsigned reason = 0;
        if ('''+checks[0]+''') reason = 1u;
        else if ('''+checks[1]+''') reason = 2u;
        if (reason) {
            if (!(gHesCompositionSeen.load(std::memory_order_relaxed) & reason))
                gHesCompositionSeen.fetch_or(reason, std::memory_order_relaxed);
            return NO;
        }
    }
    return YES;''')
    text=replace(text,original,helper+'''

static std::atomic<unsigned> gHesCompositionSeen{0};
'''+code)
    anchor='    if (__builtin_expect(hasDirectCaptureWrite && !hasAnyPresent &&'
    text=replace(text,anchor,'''    if (st && st->_acceleratorPort && nm_v2_is_window_server_proc()) {
        static std::atomic<unsigned> sent{0};
        const unsigned seen = gHesCompositionSeen.load(std::memory_order_relaxed);
        if (__builtin_expect((seen & ~sent.load(std::memory_order_relaxed)) != 0, 0)) {
            const unsigned first = seen & ~sent.fetch_or(seen, std::memory_order_relaxed);
            if (first & 1u) nm_hes_stage(st->_acceleratorPort, 0x6b00);
            if (first & 2u) nm_hes_stage(st->_acceleratorPort, 0x6b01);
        }
    }
'''+anchor)
    target.write_text(text)
