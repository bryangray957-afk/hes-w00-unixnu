// Host-only test. The reserved dispatch represents a worker which has not
// started yet. A caller draining external updates must not wait for it.
extern "C" bool hes_test_inline_drain(id<MTLDevice> dev) {
    NMV2CommandQueue *q=(NMV2CommandQueue *)[dev newCommandQueue];
    if (!q || !q->_queueCond) return false;
    [q->_queueCond lock];
    q->_submitWorkerDispatched=YES;
    [q->_queueCond unlock];
    NSMutableArray *work=[NSMutableArray array];
    for (unsigned k=0;k<8;++k) {
        NMV2CommandBuffer *cb=(NMV2CommandBuffer *)[q commandBuffer];
        if (!cb) return false;
        [work addObject:cb];
        [q _commitBuffer:cb preferInline:NO];
    }
    if (q->_readyToSubmit.count!=8 || q->_submitExecuting) return false;
#ifdef HES_TEST_SUBMIT_PREFIX
    if(q->_hesIssued.load()!=8 || q->_hesPosted.load()!=0)return false;
    [q _hesWaitThrough:3];
    if(q->_finishedSubmitSeq!=3 || q->_hesPosted.load()!=3 ||
       q->_readyToSubmit.count!=5 || q->_pendingSubmitCount!=5 || q->_submitExecuting)return false;
    [q _hesWaitThrough:3];
    if(q->_readyToSubmit.count!=5 || !q->_submitWorkerDispatched)return false;
#endif
    {
        NMV2ThreadPtrScope scope(&tNMV2ActiveSubmitQueue, (__bridge const void *)q);
        [q _waitForPendingSubmissions];
        if (q->_readyToSubmit.count!=8-q->_finishedSubmitSeq) return false;
    }
    [q _waitForPendingSubmissions];
    if (!q->_submitWorkerDispatched || q->_readyToSubmit.count || q->_submitExecuting ||
        q->_currentExecutingCB || q->_inFlightCommitted.count || q->_pendingSubmitCount ||
        q->_issuedSubmitSeq!=8 || q->_finishedSubmitSeq!=q->_issuedSubmitSeq) return false;
    [q _drainSubmitWorker];
    if (q->_submitWorkerDispatched) return false;
    for (id<MTLCommandBuffer> cb in work) {
        [cb waitUntilCompleted];
        if (cb.status!=MTLCommandBufferStatusCompleted) return false;
    }
#ifdef HES_TEST_SUBMIT_PREFIX
    // The worker is reserved but not running. A committed CB behind an
    // explicit enqueue gap must stay outside the current snapshot.
    [q->_queueCond lock];
    q->_submitWorkerDispatched=YES;
    [q->_queueCond unlock];
    NMV2CommandBuffer *first=(NMV2CommandBuffer *)[q commandBuffer];
    NMV2CommandBuffer *last=(NMV2CommandBuffer *)[q commandBuffer];
    [first enqueue];
    [q _commitBuffer:last preferInline:NO];
    if(q->_hesIssued.load()!=8 || last->_queuedForSubmit.load())return false;
    [q _commitBuffer:first preferInline:NO];
    if(q->_hesIssued.load()!=10 || !last->_queuedForSubmit.load())return false;
    [q _hesWaitThrough:9];
    if(q->_hesPosted.load()!=9 || q->_readyToSubmit.count!=1)return false;
    [q _drainSubmitWorker];
    if(q->_hesPosted.load()!=10 || q->_pendingSubmitCount || q->_submitWorkerDispatched)return false;
    [first waitUntilCompleted];[last waitUntilCompleted];
    if(first.status!=MTLCommandBufferStatusCompleted || last.status!=MTLCommandBufferStatusCompleted)
        return false;
    // A scheduled-only frame must run both callbacks exactly in order.
    // Prefix publication must not impersonate GPU completion.
    NMV2CommandBuffer *frame=(NMV2CommandBuffer *)[q commandBuffer];
    if(!frame)return false;
    dispatch_semaphore_t scheduled=dispatch_semaphore_create(0);
    dispatch_semaphore_t completed=dispatch_semaphore_create(0);
    [frame addScheduledHandler:^(id<MTLCommandBuffer>){
        dispatch_semaphore_signal(scheduled);
    }];
    [frame addCompletedHandler:^(id<MTLCommandBuffer>){
        if(!dispatch_semaphore_wait(scheduled,DISPATCH_TIME_NOW))
            dispatch_semaphore_signal(completed);
    }];
    frame->_hesFrameSubmit=YES;
    frame->_hesFrameScheduled=YES;
    [q _commitBuffer:frame preferInline:NO];
    [q _hesWaitThrough:11];
    if(q->_hesPosted.load()<11 || !frame->_submitDoneAtomic.load())return false;
    [frame waitUntilCompleted];
    if(dispatch_semaphore_wait(completed,dispatch_time(DISPATCH_TIME_NOW,2*NSEC_PER_SEC)))return false;
    if(frame.status!=MTLCommandBufferStatusCompleted)return false;
#endif
    return true;
}
