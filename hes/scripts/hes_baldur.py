"""Rebase the portable Baldur changes onto a staged HES NativeMetal tree."""
from pathlib import Path
import os
import hashlib
import re
import subprocess

ROOT=Path(__file__).resolve().parents[2]
BOARD=ROOT/'UniXNU-baldur'
REV='5360e6ec167ba5ff66f029d6a69c336790c41d33'
ORDER=('pass-timing','planner','pass-index','retained-cache','air-hoist','air-occupancy',
       'reloc-index','function-clone','nocopy-usage','block-region','direct-index',
       'scissor','descriptor-snapshot','private-bgra')

def omit(patch, first, after):
    if patch.count(first)!=1 or patch.count(after)!=1:
        raise ValueError('Baldur patch contract changed')
    i=patch.index(first)
    return patch[:i]+patch[patch.index(after,i):]

OBJC='objc/NativeAdrenoMetalV2/NativeAdrenoMetalV2.mm'
TEST='objc/NativeAdrenoMetalV2/tests/nmv2_objc_runtime_test.mm'

def donor(name):
    path='patches/native-metal/baldur-'+name+'.patch'
    return subprocess.check_output(['git','-C',BOARD,'show',REV+':'+path]).decode()

def replace(s,old,new,count=1):
    if s.count(old)!=count:
        raise ValueError('unexpected HES Metal base at '+old[:80])
    return s.replace(old,new)

def additions(patch,hunk):
    start='@@ -'+str(hunk)+','
    if patch.count(start)!=1:
        raise ValueError('missing Baldur hunk '+start)
    block=patch.split(start)[1].split('\n@@ ')[0].split('\ndiff --git')[0]
    return ''.join(line[1:] for line in block.splitlines(keepends=True) if line.startswith('+'))

def descriptors(src,body):
    # HES already has acquire/release publication but previously keyed only
    # on VA. R138 supersedes the older descriptor prefix hash. Reuse the
    # direct pinned buffer proof only when its own token is still live.
    view=donor('buffer-shape')
    m=src/OBJC
    s=m.read_text()
    a=s.index('    uint64_t _cachedA740DescGpuVa;')
    b=s.index('    std::atomic<uint8_t> _cachedA740DescState;',a)
    s=s[:a]+additions(body,11584)+additions(view,11588)+s[b:]
    anchor='@interface NMV2Heap : NMV2Object'
    helper=additions(view,11666).split('        t->_cachedA740DescGpuVa')[0]
    test=additions(body,11615)+'}\n\n'
    if '_xr10FP16' in s:
        raise ValueError('review new HES XR layout')
    test=replace(test,'!t->_xr10FP16 && ','')
    test=replace(test,'!t->_parentTexture && !t->_parentBuffer &&',
                 '!t->_parentTexture && (!t->_parentBuffer || baldur_pinned_view(t)) &&')
    s=replace(s,anchor,helper+test+anchor)
    anchor='    tex->_res = viewInfo;\n    tex->_desc = [desc copy];\n'
    s=replace(s,anchor,anchor+additions(view,15770))
    s,n=re.subn(r'(?m)^ +_cachedA740DescGpuVa = 0ULL;\n','',s)
    if n!=3:
        raise ValueError('check texture purge paths')
    s=replace(s,'_cachedA740DescState.store(0u,','_cachedA740DescState.store(3u,',5)
    s=replace(s,'    if (_cachedA740DescState.load(std::memory_order_acquire) == 2u && _cachedA740DescGpuVa == _res.gpu_va) {',
        '    const auto cacheState = _cachedA740DescState.load(std::memory_order_acquire);\n'
        '    if (cacheState == 2u && baldur_texture_hit(self)) {')
    s=replace(s,'    if (_cachedA740DescState.compare_exchange_strong(expected, 1u,',
              '    if (cacheState == 0u && _cachedA740DescState.compare_exchange_strong(expected, 1u,')
    s=replace(s,'        _cachedA740DescGpuVa = _res.gpu_va;\n'
                '        _cachedA740DescState.store(2u, std::memory_order_release);',
              '        _baldurInputs=baldur_texture_inputs(self);\n'
              '        baldur_texture_shape(self,_baldurShape);\n'
              '        expected=1u;\n'
              '        _cachedA740DescState.compare_exchange_strong(expected, 2u, std::memory_order_release,\n'
              '                                                     std::memory_order_relaxed);')
    s=replace(s,'                    tex->_cachedA740DescGpuVa == tex->_res.gpu_va &&\n'
                '                    tex->_res.gpu_va != 0ULL) {',additions(body,38070).rstrip())
    if '_cachedA740DescGpuVa' in s:
        raise ValueError('incomplete texture transition')
    m.write_text(s)

def private_bgra_test(src,body):
    m=src/TEST
    anchor='int main() {'
    code="""static void test_hes_bgra_layout(id<MTLDevice> dev) {
    // HES uses internal compression where available. This is specifically
    // the uncompressed fallback, so select it before the first allocation.
    if (!getenv("NATIVE_METAL_DISABLE_UBWC")) return;
    const auto saved=nm_v2_host_test_set_chip_id(dev, NM_AIR_CHIP_ADRENO_840);
    MTLTextureDescriptor *a840BigDesc=[MTLTextureDescriptor texture2DDescriptorWithPixelFormat:
        MTLPixelFormatBGRA8Unorm width:1024 height:576 mipmapped:NO];
    a840BigDesc.storageMode=MTLStorageModePrivate;
    a840BigDesc.usage=MTLTextureUsageShaderRead | MTLTextureUsageRenderTarget;
    id<MTLTexture> a840DevBig=[dev newTextureWithDescriptor:a840BigDesc];
    assert(a840DevBig);
    MTLTextureDescriptor *ssDesc=[a840BigDesc copy];
    ssDesc.width=128;
"""+additions(body,3582)+"""    (void)nm_v2_host_test_set_chip_id(dev,saved);
}

"""
    s=replace(m.read_text(),anchor,code+anchor)
    anchor='        NMV2_RUN_TEST(test_baldur_descriptor_snapshot, dev);'
    m.write_text(replace(s,anchor,anchor+'\n        NMV2_RUN_TEST(test_hes_bgra_layout, dev);'))

def sync_fastpath(src):
    # R150, limited to the common commit/drain interface. No assumption
    # about the HES kernel's seed, mapped-status or coherency ABI.
    body=donor('sync-fastpath')
    for contract in ('if (nRoots == 0u)', 'NM_V2_DISABLE_DRAIN_INLINE_TAKEOVER',
                     'head->_hasShadowAtCommit', 'head->_inlineSafeWaitsAtCommit'):
        if contract not in body:
            raise ValueError('Baldur sync contract')
    m=src/OBJC
    s=m.read_text()
    # The same sweep and commit path applies to the empty import set.
    # Overflow or incomplete leases return UINT32_MAX and still scan.
    old='    if (!_ioSurfaceRootCond || !_liveIoSurfaceRoots || cpuTagDisabled) {'
    start=s.index(old)
    end=s.index('    const bool profCommitSub',start)
    shortcut=s[start:end].replace(old,'    if (nRoots == 0u) {')
    anchor='    const uint32_t nRoots = nm_v2_batch_import_roots(_dev, batch, usedRoots, 128);\n'
    s=replace(s,anchor,anchor+shortcut)
    # Reuse HES's own merge, submit, accounting and unwind paths. The
    # outside caller never clears another thread's dispatch reservation.
    s=replace(s,'- (void)_drainSubmitWorker;', '- (void)_drainSubmitWorker;\n- (void)_hesDrain:(BOOL)help;')
    anchor='- (void)_drainSubmitWorker {'
    s=replace(s,anchor,anchor+' [self _hesDrain:NO]; }\n- (void)_hesDrain:(BOOL)help {')
    a=s.index('- (void)_hesDrain:(BOOL)help {')
    b=s.index('- (id<MTLCommandBuffer>)commandBuffer {',a)
    w=s[a:b]
    anchor='            item = _readyToSubmit[0];'
    w=replace(w,anchor,anchor+"""
            if (help && (item->_hasShadowAtCommit || item->_hasDirectCaptureWrite ||
                item->_hasScheduledHandlerAtomic.load(std::memory_order_acquire) ||
                ((item->_waitFlagAtCommit || item->_hasSegmentsAtCommit) && !item->_inlineSafeWaitsAtCommit))) {
                if (!_submitWorkerDispatched) [self _scheduleSubmitDrainLocked];
                ++_queueCondWaiters;
                [_queueCond wait];
                --_queueCondWaiters;
                [_queueCond unlock];
                continue;
            }""")
    w=replace(w,'            _submitWorkerDispatched = NO;', '            if (!help) _submitWorkerDispatched = NO;')
    s=s[:a]+w+s[b:]
    anchor='- (void)_waitForPendingSubmissions {\n    if ([self _isOnSubmitQueue]) return;'
    s=replace(s,anchor,r"""- (void)_waitForPendingSubmissions {
    if ([self _isOnSubmitQueue] || tNMV2ActiveSubmitQueue == (__bridge const void *)self) return;
    static const bool disable = []{
        const auto *e=getenv("NM_V2_DISABLE_DRAIN_INLINE_TAKEOVER");
        return e && *e && *e!='0';
    }();
    if (!disable && !tNMV2ActiveSubmitQueue) {
        [self _hesDrain:YES];
        return;
    }""")
    anchor='extern "C" bool baldur_test_snapshot('
    test=(ROOT/'hes/gpu/hes-drain-test.inc').read_text()
    m.write_text(replace(s,anchor,test+'\n'+anchor))
    t=src/TEST
    anchor='int main() {'
    s=replace(t.read_text(),anchor,"""extern "C" bool hes_test_inline_drain(id<MTLDevice>);
static void test_hes_inline_drain(id<MTLDevice> dev) {
    assert(hes_test_inline_drain(dev));
}

"""+anchor)
    anchor='        NMV2_RUN_TEST(test_hes_bgra_layout, dev);'
    t.write_text(replace(s,anchor,anchor+'\n        NMV2_RUN_TEST(test_hes_inline_drain, dev);'))

def import_hunks(text, patch, *ids):
    """Port exact hunks from the pinned Baldur tree, matching context, not line offsets."""
    for number in ids:
        matches=re.findall(r'^@@ -'+str(number)+r',[0-9]+ [^\n]*\n((?:(?!--- a/)[ +\-].*\n)+)',patch,re.M)
        if len(matches)!=1:
            raise ValueError(f'Ambiguous Baldur hunk {number}')
        lines=matches[0].splitlines(keepends=True)
        original=''.join(line[1:] for line in lines if line[0]!='+')
        updated=''.join(line[1:] for line in lines if line[0]!='-')
        text=replace(text,original,updated)
    return text


def kernel_sync(*,dvfs=False):
    """Reuse the R159 cache loop for the kernel's full FP16 CPU copy."""
    if os.getenv('HES_PUBLIC_CI')=='1':
        span='''static void nm_v2_arm64_civac_span(uintptr_t start, uintptr_t end) {
    const uintptr_t kLine = 64u;
    __asm__ volatile("dmb sy" ::: "memory");
    uintptr_t cur = start & ~(kLine - 1u);
    for (; cur < end; cur += kLine) {
        __asm__ volatile("dc civac, %0" :: "r"(cur) : "memory");
    }
    __asm__ volatile("dsb sy" ::: "memory");
}
'''
        return ('// SPDX-License-Identifier: BSD-2-Clause-Patent\n'
                '// Public CI standalone ARM64 64-byte CIVAC span\n'
                '#include <stdint.h>\n#if !defined(__aarch64__)\n#error "A840 requires arm64"\n#endif\n'
                '#define HES_SYNC_PAIR 1\n#define HES_BALDUR_SYNC 1\n'+
                ('#define HES_BALDUR_DVFS 1\n' if dvfs else '')+span+
                '#include "'+str(ROOT/'hes/display/HesFrameSync.c')+'"\n')
    src=additions(donor('direct-ios-fast-inv'),10073)
    if 'constexpr size_t kThreads = 4u;' not in src or 'total >= (4u << 20)' not in src:
        raise ValueError('Baldur R159 slice contract changed')
    span=src[src.index('static void nm_v2_arm64_civac_span('):src.index('static void nm_v2_arm64_civac_slice(')]
    if span.count('dc civac,')!=9 or span.count('dsb sy')!=1:
        raise ValueError('Baldur R159 cache loop changed')
    span=replace(span,'constexpr uintptr_t kLine = 64u;', 'const uintptr_t kLine = 64u;')
    # XNU FlushPoC_DcacheRegion also orders prior accesses before CIVAC.
    span=replace(span,'    uintptr_t cur =','    __asm__ volatile("dmb sy" ::: "memory");\n    uintptr_t cur =')
    return ('// SPDX-License-Identifier: BSD-2-Clause-Patent\n'
            '// UniXNU-baldur R159 baldur-direct-ios-fast-inv.patch\n'
            '#include <stdint.h>\n#if !defined(__aarch64__)\n#error "A840 requires arm64"\n#endif\n'
            '#define HES_SYNC_PAIR 1\n#define HES_BALDUR_SYNC 1\n'+
            ('#define HES_BALDUR_DVFS 1\n' if dvfs else '')+span+
            '#include "'+str(ROOT/'hes/display/HesFrameSync.c')+'"\n')


def desktop_overlay(read):
    """R150 / R159 / R168b on top of the HES Gen8 renderer, BSD-2-Clause-Patent."""
    visual=donor('a840-visual-fixes')
    direct=donor('direct-ios-fast-inv')
    ubwc=donor('a840-private-ubwc6')
    routing=donor('a840-weather-route')
    header='objc/NativeAdrenoMetalV2/NativeMetalV2FFI.h'
    emitter='cpp/pm4-a740/src/emitter.cpp'
    backend='rust/backend-xnu-adreno/src/lib.rs'
    ffi='rust/native-metal-v2-ffi/src/lib.rs'

    # HES already has the Gen8 64-entry compute branch stack and an unrolled
    # cache loop. Import Baldur's lease lifetime and completion-side paths.
    mm=import_hunks(read(OBJC),visual,3870,9649,9986,9994,10019,10030)
    mm=import_hunks(mm,direct,10073,10132)
    # HES does not collect per-command-buffer profiler timestamps. Keep the
    # same fence wait and the R159 non-WindowServer capture gate.
    wait='            (void)nm_v2_wait_fence(st->_dev, capFence, nm_v2_fence_wait_timeout_ns());'
    cap=additions(visual,28328).split('                nm_v2_is_a840_chip(')[0]
    mm=replace(mm,wait,cap+additions(direct,28621).rstrip()+'\n            }')
    # HES supports just the A840 SKU. Restrict new private colour RTs to
    # Baldur's format/usage matrix. Shared surfaces, heaps, depth and MSAA
    # still follow their own HES allocation and visibility contracts.
    helper='''static inline BOOL nm_v2_is_a840_chip(uint32_t chip) {
    return chip == NM_ADRENO840_CHIP_ID;
}

'''
    anchor='static inline int nm_v2_scheduled_present_env_override(void) {'
    mm=replace(mm,anchor,helper+additions(ubwc,1482)+'\n'+anchor)
    anchor='    const BOOL ubwcEligible =\n        !sDisableUbwc &&\n        (is2dOrMsaa || isDepthArrayUbwc || is3dUbwc) &&'
    mm=replace(mm,anchor,'''    const BOOL baldurPrivateRT = nm_v2_is_a840_chip(chipId) &&
        desc.storageMode == MTLStorageModePrivate && !isDepthStencil &&
        (desc.usage & MTLTextureUsageRenderTarget);
    const BOOL ubwcEligible =
        !sDisableUbwc &&
        (!baldurPrivateRT || nm_v2_a840_private_ubwc6_ok(chipId, desc, fmt, sampleCount, mips, layers)) &&
        (is2dOrMsaa || isDepthArrayUbwc || is3dUbwc) &&''')
    # Leave scheduled presentation opt-in and preserve explicit overrides.
    anchor='    return (chipId == NM_ADRENO750_CHIP_ID) ? YES : NO;\n}'
    start=mm.index('static inline BOOL nm_v2_scheduled_present_enabled(')
    end=mm.index(anchor,start)
    weather=additions(routing,1569)
    mm=mm[:end]+'''#if defined(__APPLE__) && !defined(NM_V2_HOST_TEST)
    if (chipId == NM_ADRENO840_CHIP_ID) {
        const char *p = getprogname();
'''+weather[weather.index('        const char *v = getenv("BALDUR_WEATHER_SCHED");'):weather.index('#endif')]+'''    }
#endif
'''+mm[end:]

    # Keep the A840 WindowServer classes, descriptor validation and fallback
    # exactly as in R168b. Read the environment only at process startup.
    # Never poll a shared /tmp path in the compositor's command loop.
    route=import_hunks(read(emitter),routing,9,6448)
    # HES selects Gen8 in the translation unit. The descriptor packer
    # already knows the chip and takes only the five remaining arguments.
    route=replace(route,'pack_fb_fetch_descriptors(limits.chip_id, rp, nullptr,',
                        'pack_fb_fetch_descriptors(rp, nullptr,')
    a=route.index('                        static std::atomic<uint32_t> sWsPollTick')
    b=route.index('                        if (wsMask && limits.chip_id',a)
    route=route[:a]+'''                        static const int wsMask = []() {
                            const char *v = isWsProc ? std::getenv("BALDUR_WS_ROUTE") : nullptr;
                            return v ? static_cast<int>(std::strtol(v, nullptr, 0)) & 0x1f : 0;
                        }();
'''+route[b:]

    # R159 returns the recorded CPU span while locked, then does synchronous
    # dispatch_apply outside both locks. This board has cacheable owned BOs,
    # so omit only the donor's write-combined owned-buffer branches.
    rust=import_hunks(read(backend),direct,5429)
    rust=replace(rust,'        } else if !bo.is_imported && self.owned_wc_nc {\n            arm64_dsb_sy();\n','')
    bridge=import_hunks(read(ffi),direct,5664)
    bridge=replace(bridge,'        } else if g.backend.owned_wc_nc() && !g.backend.is_imported_id(root_tok.id) {\n            backend_xnu_adreno::arm64_dsb_sy();\n','')
    return {OBJC:mm, emitter:route, header:import_hunks(read(header),direct,189),
            backend:rust, ffi:bridge}


def context_packets(source):
    # Baldur R100, baldur-packets.patch. Our Gen8 builders mark absent
    # registers with zero. Keep the local filter and the count of nonzero
    # pairs, including all-empty lists. Never import another GPU's masks.
    body=donor('packets')
    validate=additions(body,910)
    validate=validate[validate.index('    size_t kept_count'):validate.index('    // Preserve')]
    validate=replace(validate,'filter && a8xx_reg_cp_protected(reg)','NM_PM4_IS_GEN8 && !reg')
    emit=replace(additions(body,947),'a8xx_reg_cp_protected(reg_vals[i].first)',
                 'NM_PM4_IS_GEN8 && !reg_vals[i].first')
    start=source.index('NmEmitStatus IbWriter::emit_context_reg_bunch(const std::pair')
    a=source.index('#if NM_PM4_IS_GEN8',start)
    b=source.index('    if (!segment_open_',a)
    c=source.index('    for (size_t i = 0;',b)
    d=source.index('    const uint32_t hdr = pm4_pkt7_hdr',c)
    e=source.index('    for (size_t i = 0;',d)
    f=source.index('    seg.word_count += total_dwords;',e)
    if ('return emit_context_reg_bunch(kept.data(), kept.size());' not in source[a:b] or
            'reg >= 0xC000u' not in source[c:d] or 'reg_vals[i].second' not in source[e:f]):
        raise ValueError('unexpected HES packet filter')
    header=replace(source[b:c]+'''    if (invalid) return NM_EMIT_ERR_INVALID_ARGUMENT;
'''+source[d:e],'count * 2u','kept_count * 2u',2)
    return (source[:a]+'''    // UniXNU-baldur baldur-packets.patch (BSD-2-Clause-Patent)
    // Copyright (c) 2026, UniXNU contributors. All rights reserved.
    if (!reg_vals || !count || count > 0x3FFFu / 2u)
        return NM_EMIT_ERR_INVALID_ARGUMENT;
'''+validate+header+emit+'    }\n'+source[f:])


def adapt(src, *, gmem=False, desktop=False, packets=False):
    src=src.resolve(strict=True)
    if src==ROOT/'NativeMetal' or (src/'.git').exists() or not (src/'.driver-rev').is_file():
        raise ValueError('needs isolated HES Metal sources')
    env=dict(os.environ,GIT_CEILING_DIRECTORIES=str(src.parent))
    for name in ORDER:
        # Keep the original license notices and always use the reviewed commit.
        body=donor(name)
        options=[]
        if name=='descriptor-snapshot':
            descriptors(src,body)
            body=omit(body,'@@ -11584,','@@ -49478,')
        elif name=='scissor':
            options.extend(['-C1','--exclude=cpp/pm4-a740/tests/*'])
            body=body.replace('emit_vertex_input_state(IbWriter &writer, const NmVertexInputPayload &pl);',
                              'emit_vertex_input_state(IbWriter &writer, const NmVertexInputPayload &pl, uint32_t sideband = 0);')
            body=body.replace('nm_chip_a8xx &&','dst_writer.chip_id() == NM_ADRENO840_CHIP_ID &&')
            body=body.replace('writer.is_a8xx() &&','writer.chip_id() == NM_ADRENO840_CHIP_ID &&')
        elif name=='private-bgra':
            options.append('--include='+OBJC)
            private_bgra_test(src,body)
        elif name=='planner':
            # HES destructures PlannedRenderPipeline after ending the pass.
            body=body.replace('                     let (\n@@ -7016,',
                               '                     let PlannedRenderPipeline {\n@@ -7016,')
        elif name=='function-clone':
            # Retain HES scheduled presentation. It uses a different helper.
            body=omit(body,'@@ -1537,','@@ -23358,')
        elif name=='reloc-index':
            # The OPPO-specific A8xx test driver is absent here. Exercise
            # the HES PM4 builder and packet parity tests separately.
            options.append('--include=cpp/pm4-a740/src/emitter.cpp')
            body=body.replace('lazy_relocs = nm_chip_a8xx &&','lazy_relocs = NM_PM4_IS_GEN8 &&')
        subprocess.run(['git','apply','--whitespace=nowarn',*options,'-'],cwd=src,
                       input=body.encode(),check=True,env=env)
    sync_fastpath(src)
    if gmem:
        # R164/M7 + R169 rebased for per-generation HES PM4 translation units.
        # Keep the shared kernel ABI and the v10 staging path intact.
        # Keep the HES cache-maintenance contract even if WC mappings change.
        for name in ('gmem','gl','cache'):
            patch=ROOT/f'hes/gpu/hes-a840-{name}.patch'
            subprocess.run(['git','apply','--whitespace=error',patch],cwd=src,
                           check=True,env=env)
    if desktop:
        if not gmem:
            raise ValueError('Baldur desktop requires the A840 GMEM overlay')
        for path,body in desktop_overlay(lambda name:(src/name).read_text()).items():
            (src/path).write_text(body)
    if packets:
        if not desktop:raise ValueError('A840 packet compaction needs the desktop overlay')
        writer=src/'cpp/pm4-a740/src/ib_writer.cpp'
        writer.write_text(context_packets(writer.read_text()))
        # The R150 host comparison found stack exhaustion in prepare_batch_impl
        # on a default 512 KiB worker. Grow only the virtual reservation. Never
        # shrink a larger platform default or change the scheduling policy.
        mm=src/OBJC
        anchor='        // The thread keeps the executor alive until it exits.'
        mm.write_text(replace(mm.read_text(),anchor,'''        size_t hesStack = 0;
        if (pthread_attr_getstacksize(&attr, &hesStack) == 0 && hesStack < (1u << 20))
            (void)pthread_attr_setstacksize(&attr, 1u << 20);
'''+anchor))
    (src/'.hes-baldur-rev').write_text(REV+'\n'+('a840-gmem\n' if gmem else ''))


def fingerprint(src):
    # The local HES Gen8 checkout may contain uncommitted changes. Cover
    # the actual build inputs instead of trusting its Git revision alone.
    h=hashlib.sha256()
    for d in ('cpp','objc','rust','schema','manifests'):
        for f in sorted((src/d).rglob('*')):
            if f.is_file() and f.suffix not in ('.pyc',) and f.name!='.DS_Store':
                h.update(f.relative_to(src).as_posix().encode()+b'\0')
                h.update(hashlib.sha256(f.read_bytes()).digest())
    for f in ('Cargo.toml','Cargo.lock','.driver-rev','.hes-baldur-rev'):
        h.update(hashlib.sha256((src/f).read_bytes()).digest())
    return h.hexdigest()
