"""Only the submitted FIFO prefix belongs to a WindowServer external update."""
from hes_baldur import replace


def bounded(s):
    a='extern "C" bool hes_test_inline_drain('
    s=replace(s,a,'#define HES_TEST_SUBMIT_PREFIX 1\n'+a)
    # Keep the existing FIFO and its worker token. Publish only after a
    # contiguous prefix becomes ready, not for an explicit enqueue gap.
    a='    uint64_t _issuedSubmitSeq;'
    s=replace(s,a,'''    std::atomic<uint64_t> _hesIssued, _hesPosted;
'''+a)
    a='    _readyToSubmit = [[NSMutableArray alloc] init];'
    s=replace(s,a,a+'''
    _hesIssued.store(0,std::memory_order_relaxed);
    _hesPosted.store(0,std::memory_order_relaxed);''')
    s=replace(s,'    BOOL _queuedForSubmit;', '''    std::atomic<bool> _queuedForSubmit;
    BOOL _hesFrameSubmit, _hesFrameScheduled;''')
    a='    cb->_submitDoneAtomic.store(false, std::memory_order_relaxed);'
    s=replace(s,a,a+'''
    cb->_queuedForSubmit.store(false,std::memory_order_relaxed);''')
    s=replace(s,'            head->_queuedForSubmit = YES;\n','')
    a='            [_readyToSubmit addObject:head];'
    s=replace(s,a,a+'''
            _hesIssued.store(_issuedSubmitSeq,std::memory_order_release);
            head->_queuedForSubmit.store(true,std::memory_order_release);''')
    a='                canAsync=HesWsDispatch::async(hsMask,hesCa && hsScheduled);'
    s=replace(s,a,a+'''
                _hesFrameSubmit=canAsync && hesCa;
                _hesFrameScheduled=_hesFrameSubmit && hsMask==64;''')
    s=replace(s,'''                [_queue->_queueCond lock];
                const BOOL queued = _queuedForSubmit;
                [_queue->_queueCond unlock];''',
              '''                const BOOL queued = _queuedForSubmit.load(std::memory_order_acquire);''')
    # The finished sequence remains authoritative for normal Metal callers.
    # Mirror it on every completion path (inline, submit-queue, and worker).
    for obj,n in [('item',3),('f',1)]:
        a='_finishedSubmitSeq = '+obj+'->_submitSeq;'
        if s.count(a)!=n:
            raise ValueError('HES submit completion paths changed')
        s=''.join(line+(line[:line.index(a)]+'_hesPosted.store(_finishedSubmitSeq,std::memory_order_release);\n'
                        if a in line else '') for line in s.splitlines(True))
    # A scheduled-only buffer reaches this point AFTER the scheduled
    # drainer has been handed to its fixed callback queue. Publish the
    # submitted prefix only. Keep the worker token and both Metal callbacks.
    issued=s.index('    if (needSchedDrainer) {')
    posted=s.index('    const BOOL needSyncRetire = tailReservationsHeld || hasShadowedPresent;',issued)
    if '[self _markSubmitDoneWithQueue:cbQ];' not in s[issued:posted] or \
       '[self _runScheduledDrainerOnQueue:cbQ];' not in s[issued:posted]:
        raise ValueError('WS scheduled callback publication changed')
    a='    const BOOL needSyncRetire = tailReservationsHeld || hasShadowedPresent;'
    s=replace(s,a,a+'''
    if (_hesFrameSubmit && _queue && _submitSeq && tailCommitOk && submittedFence &&
        !needSyncRetire && !hasAnyPresent && !_hasShadowAtCommit && !_hasDirectCaptureWrite &&
        !_waitFlagAtCommit && !_hasSegmentsAtCommit && !_hasTailSignalsAtCommit &&
        !coalescedFollowers.count && _submitDoneAtomic.load(std::memory_order_acquire) &&
        (!needSchedDrainer || (_hesFrameScheduled && cbQ))) {
        _queue->_hesPosted.store(_submitSeq,std::memory_order_release);
        [_queue->_queueCond lock];
        if (_queue->_queueCondWaiters) [_queue->_queueCond broadcast];
        [_queue->_queueCond unlock];
    }''')
    return snapshots(s)


def snapshots(s):
    a='- (void)_hesDrain:(BOOL)help'
    s=replace(s,a,a+' through:(uint64_t)limit',2)
    s=replace(s,'[self _hesDrain:NO];','[self _hesDrain:NO through:0];')
    s=replace(s,'- (void)_waitForPendingSubmissions;',
              '- (void)_hesWaitThrough:(uint64_t)limit;\n- (void)_waitForPendingSubmissions;')
    i=s.index('- (void)_hesDrain:(BOOL)help through:(uint64_t)limit {')
    j=s.index('- (id<MTLCommandBuffer>)commandBuffer {',i)
    w=s[i:j]
    w=replace(w,'        while (_submitExecuting) {','''        while (_submitExecuting &&
               (!limit || _hesPosted.load(std::memory_order_acquire)<limit)) {''')
    a='        if (_readyToSubmit.count > 0) {'
    w=replace(w,a,'''        if (limit && _hesPosted.load(std::memory_order_acquire)>=limit) {
            // A producer can enqueue behind the inline owner without
            // scheduling a worker. Leave a worker for that suffix.
            if (!_submitExecuting && _readyToSubmit.count && !_submitWorkerDispatched)
                [self _scheduleSubmitDrainLocked];
            [_queueCond unlock];
            return;
        }
'''+a)
    a='                    NMV2CommandBuffer *cand = _readyToSubmit[0];'
    w=replace(w,a,a+'''
                    if (limit && cand->_submitSeq>limit) break;''')
    s=s[:i]+w+s[j:]
    i=s.index('- (void)_waitForPendingSubmissions {')
    j=s.index('- (void)setCommandDataCorruptModeSPI:',i)
    w=s[i:j]
    a='- (void)_waitForPendingSubmissions {'
    w=replace(w,a,a+''' [self _hesWaitThrough:0]; }
- (void)_hesWaitThrough:(uint64_t)limit {
    if (limit && _hesPosted.load(std::memory_order_acquire)>=limit) return;''')
    w=replace(w,'[self _hesDrain:YES];','[self _hesDrain:YES through:limit];')
    w=replace(w,'    while (_submitExecuting || _readyToSubmit.count > 0) {',
              '''    while (limit ? (_hesPosted.load(std::memory_order_acquire)<limit)
                 : (_submitExecuting || _readyToSubmit.count > 0)) {''')
    s=s[:i]+w+s[j:]
    s=replace(s,'static void nm_v2_ws_drain_pending_submits(void)',
              'static void nm_v2_ws_drain_pending_submits(bool frame)',2)
    s=replace(s,'                nm_v2_ws_drain_pending_submits();',
              '                nm_v2_ws_drain_pending_submits(hsStart!=0);')
    return replace(s,'''    for (NMV2CommandQueue *q in queues) {
        [q _waitForPendingSubmissions];
    }''','''    static const bool full=[]{
        const char *e=getenv("HES_DISABLE_WS_PREFIX");
        return e && *e && *e!='0';
    }();
    if (!frame || full) {
        for (NMV2CommandQueue *q in queues) [q _waitForPendingSubmissions];
        return;
    }
    // Snapshot every queue before helping any one of them. The array
    // keeps weakly registered queues alive across the two passes.
    uint64_t local[16];
    std::vector<uint64_t> extra;
    const NSUInteger n=queues.count;
    if (n>16) extra.resize(n);
    auto *target=n>16 ? extra.data() : local;
    NSUInteger i=0;
    for (NMV2CommandQueue *q in queues)
        target[i++]=q->_hesIssued.load(std::memory_order_acquire);
    i=0;
    for (NMV2CommandQueue *q in queues) {
        const auto limit=target[i++];
        if (limit && q->_hesPosted.load(std::memory_order_acquire)<limit)
            [q _hesWaitThrough:limit];
    }''')
