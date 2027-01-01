"""Apply the reviewed NativeMetal submission path to a private HES A840 tree."""
from pathlib import Path
import subprocess

from hes_baldur import OBJC, ROOT, replace

REV='19d7e705ad716b3659908a7bc2eb7536de0b65e0'
METADATA_REV='46e522aa14d1ee44737b507b442fb0204e431352'
HEADER=ROOT/'hes/gpu/HesWindowSubmit.h'


def desktop_version(env):
    if env.get('HES_DESKTOP_POOL')=='1' and env.get('HES_READY_TEXTURES')!='1':
        raise ValueError('A840 GPU private textures require retirement checks')
    if env.get('HES_READY_TEXTURES')=='1' and env.get('HES_PARALLEL_RESET')!='1':
        raise ValueError('A840 ready textures require checked WC mapping')
    if env.get('HES_PARALLEL_RESET')=='1' and env.get('HES_SINGLE_RESET')!='1':
        raise ValueError('A840 parallel reset requires single reset')
    if env.get('HES_SINGLE_RESET')=='1' and env.get('HES_ORDERED_PREFIX')!='1':
        raise ValueError('A840 single reset requires ordered prefix')
    if env.get('HES_ORDERED_PREFIX')=='1' and env.get('HES_FETCH_RUNS')!='1':
        raise ValueError('A840 ordered prefix requires fetch runs')
    if env.get('HES_FETCH_RUNS')=='1' and env.get('HES_TILE_ORDER')!='1':
        raise ValueError('A840 reader runs require tile ordering')
    if env.get('HES_TILE_ORDER')=='1' and env.get('HES_PASS_COST')!='1':
        raise ValueError('A840 tile ordering requires pass cost routing')
    if env.get('HES_PASS_COST')=='1' and env.get('HES_TURNIP_PASSES')!='1':
        raise ValueError('Pass cost routing requires A840 Turnip passes')
    if env.get('HES_TURNIP_PASSES')=='1' and env.get('HES_WIDE_PASSES')!='1':
        raise ValueError('A840 Turnip pass policy requires FP16 wide passes')
    if env.get('HES_WIDE_PASSES')=='1' and env.get('HES_PASS_CHAIN')!='1':
        raise ValueError('A840 wide passes require the chained GMEM layout')
    if env.get('HES_PASS_CHAIN')=='1' and env.get('HES_SLICE_FENCE')!='1':
        raise ValueError('A840 CCU reuse requires local feedback synchronization')
    if env.get('HES_SLICE_FENCE')=='1' and env.get('HES_UI_PASSES')!='1':
        raise ValueError('A840 slice fences require desktop routing')
    if env.get('HES_UI_PASSES')=='1' and env.get('HES_TILE_BOUNDS')!='1':
        raise ValueError('A840 compositor routing requires tile bounds')
    if env.get('HES_TILE_BOUNDS')=='1' and env.get('HES_WS_FENCE')!='1':
        raise ValueError('A840 tile bounds require compositor overlap')
    if env.get('HES_WS_FENCE')=='1' and env.get('HES_CLIENT_PRESENT')!='1':
        raise ValueError('compositor overlap requires ordered presentation')
    if env.get('HES_CLIENT_PRESENT')=='1':
        if env.get('HES_WS_OVERLAP')!='1' or env.get('HES_GPU_PIPELINE','1')!='1':
            raise ValueError('ordered presentation requires the single-context GPU pipeline')
        if env.get('HES_DESKTOP_POOL')=='1':return '31'
        if env.get('HES_READY_TEXTURES')=='1':return '30'
        if env.get('HES_PARALLEL_RESET')=='1':return '29'
        if env.get('HES_SINGLE_RESET')=='1':return '28'
        if env.get('HES_ORDERED_PREFIX')=='1':return '27'
        if env.get('HES_FETCH_RUNS')=='1':return '26'
        if env.get('HES_TILE_ORDER')=='1':return '25'
        if env.get('HES_PASS_COST')=='1':return '24'
        if env.get('HES_TURNIP_PASSES')=='1':return '23'
        if env.get('HES_WIDE_PASSES')=='1':return '22'
        if env.get('HES_PASS_CHAIN')=='1':return '21'
        if env.get('HES_SLICE_FENCE')=='1':return '20'
        if env.get('HES_UI_PASSES')=='1':return '19'
        return '18' if env.get('HES_TILE_BOUNDS')=='1' else '17' if env.get('HES_WS_FENCE')=='1' else '16'
    return '15' if env.get('HES_WS_OVERLAP')=='1' else '14'


def method(text):
    start=text.index('- (BOOL)commitAndWaitUntilSubmitted {')
    return text[start:text.index('- (BOOL)commitAndWaitUntilSubmittedWithDeadline:',start)]


def sync_metadata(src):
    """Port NativeMetal 044b9ce and e162c42 to the HES compute encoder."""
    if not (src/'.hes-baldur-rev').is_file() or (src/'.git').exists():
        raise ValueError('expected staged HES renderer')
    path=src/OBJC
    source=path.read_text()
    upstream=subprocess.check_output(['git','-C',ROOT/'NativeMetal','show',METADATA_REV+':'+OBJC],text=True)
    # The cached function owns its own specialization data, including slot offsets.
    a='    memcpy(fn->_uboSlotSizes, src->_uboSlotSizes, sizeof(fn->_uboSlotSizes));'
    b='    fn->_usedBufSlotMask = src->_usedBufSlotMask;'
    i=upstream.index(a)
    clone=upstream[i:upstream.index(b,i)]
    if clone.count('fn->_uboSpec')!=7 or len(clone)>500:
        raise ValueError('unexpected UBO specialization copy')
    source=replace(source,a+'\n'+b,clone+b)
    a='    NSMutableArray<NMV2DeclaredResourceEntry *> *_declaredResources;'
    source=replace(source,a,a+'\n    BOOL _pendingDeclaredBufferWrite;')
    a='- (void)_resetComputeBatchStateOnSplit {'
    source=replace(source,a,a+'\n    _pendingDeclaredBufferWrite = NO;')
    i=source.index('- (void)memoryBarrierWithScope:(MTLBarrierScope)scope {')
    j=source.index('\n}',i)
    a='        _cmdBuf->_hasGpuCommands = YES;'
    source=source[:i]+replace(source[i:j],a,
        '        if (scope & MTLBarrierScopeBuffers) _pendingDeclaredBufferWrite = NO;\n'+a)+source[j:]
    # This branch collects accesses in one block. Its split path replays
    # declarations in full before encoding, without a second snapshot lambda.
    a='    // #510 P1 #2/#3: Collect EVERY resource touched by this dispatch'
    source=replace(source,a,'    bool declaresWritableBuffer = false;\n'+a)
    i=source.index(a)
    j=source.index('    if (nm_v2_prof_enabled() && _pipeline) {',i)
    fn=source[i:j]
    a='                    NMV2Buffer *db = (NMV2Buffer *)entry->_resource;'
    fn=replace(fn,a,a+'\n                    declaresWritableBuffer |= dw;')
    a='    const uint32_t csReflBufMask ='
    fn=replace(fn,a,'''    if (_pendingDeclaredBufferWrite) {
        [self memoryBarrierWithScope:MTLBarrierScopeBuffers];
        if (_pendingDeclaredBufferWrite) return;
    }
''' + a)
    if '_hasLastDpWords = YES;' not in fn or 'nm_v2_batch_commit_compute_bundle' not in fn:
        raise ValueError('unexpected compute dispatch')
    fn+='    _pendingDeclaredBufferWrite = declaresWritableBuffer && _dispatchType == MTLDispatchTypeSerial;\n'
    path.write_text(source[:i]+fn+source[j:])


def adapt(src):
    if not (src/'.hes-baldur-rev').is_file() or (src/'.git').exists():
        raise ValueError('expected staged HES renderer')
    target=src/OBJC
    text=target.read_text()
    main=subprocess.check_output(['git','-C',ROOT/'NativeMetal','show',REV+':'+OBJC],text=True)
    original=method(text)
    updated=method(main)
    if ('static constexpr BOOL sWsSyncCaw = YES;' not in original or
        original[original.index('    const BOOL isWs ='):]!=updated[updated.index('    const BOOL isWs ='):]):
        raise ValueError('check WindowServer queue and completion contracts')
    # Keep the two upstream opt-outs. Allow only work enqueued inside a
    # hardware update on the main thread, with the finish drain installed.
    anchor='static std::atomic<bool> gNmWsFinishHooked{false};'
    text=replace(text,anchor,HEADER.read_text().replace('#pragma once','')+
                 '\nstatic HesWindowSubmit hesWindowSubmit;\n'+anchor)
    anchor='                gNmWsExternalUpdateStartNs.store(nowNs, std::memory_order_relaxed);'
    text=replace(text,anchor,'''                if (pthread_main_np()) hesWindowSubmit.begin(nowNs, !software);
'''+anchor)
    anchor='                nm_v2_ws_drain_pending_submits();'
    text=replace(text,anchor,'''                if (pthread_main_np()) hesWindowSubmit.close();
'''+anchor)
    # Do not admit another asynchronous buffer from a reentrant callback.
    updated=replace(updated,'if (nowNs >= startNs && (nowNs - startNs) < 150000000ULL) {',
        '''if (nowNs >= startNs && hesWindowSubmit.inside(nowNs) &&
            !tNMV2ActiveSubmitQueue && ![_queue _isOnSubmitQueue]) {''')
    start=updated.index('                canAsync = (')
    end=updated.index('            }\n            if (canAsync)',start)
    updated=updated[:start]+'''                canAsync = HesWindowSubmit::candidate(
                    _hasDirectCaptureWrite, _presentedDrawables.count != 0,
                    _hasEventWaits || _pendingEventWaits.count != 0, _pendingEventSignals.count != 0,
                    _curBatchShadowSyncs.count != 0 || _committedShadowWriteRoots.count != 0,
                    _segments.count != 0, _hasScheduledHandlerAtomic.load(std::memory_order_acquire),
                    _error != nil);
'''+updated[end:]
    # A previous, explicitly enqueued CB may still be uncommitted. The
    # finish drain only sees ready/executing jobs. If ours never reached
    # that set, use the ordinary wait without committing a second time.
    updated=replace(updated,'''                [_queue _commitBuffer:self preferInline:NO];
                nm_v2_cpuprof_on_commit();
                return ([self status] != MTLCommandBufferStatusError);''',
        '''                [_queue _commitBuffer:self preferInline:NO];
                nm_v2_cpuprof_on_commit();
                [_queue->_queueCond lock];
                const BOOL queued = _queuedForSubmit;
                [_queue->_queueCond unlock];
                if (queued) {
                    // First successful offload and sparse milestones only.
                    static uint32_t posted;
                    ++posted;
                    if (_deviceState && (posted == 1 || posted == 64 || posted == 512 ||
                        posted == 2048)) {
                        nm_hes_stage(_deviceState->_acceleratorPort,
                            (uint16_t)(0x6900u | __builtin_ctz(posted)));
                    }
                    return ([self status] != MTLCommandBufferStatusError);
                }
                goto hesWaitForSubmit;''')
    anchor='    if (!_submitDoneAtomic.load(std::memory_order_acquire)) {'
    updated=replace(updated,anchor,'hesWaitForSubmit:\n'+anchor)
    text=replace(text,original,updated)
    target.write_text(text)
