"""Wire the single-context HWSCHED completion path into the HES build only."""
from pathlib import Path
import os

def one(body, old, new):
    if body.count(old) != 1:
        raise ValueError('async HWSCHED anchor changed: '+old)
    return body.replace(old,new)

def instrument_submit(src):
    # The HES single ring numbers its own submissions. fence_issued_ advances
    # on the preemption path only. Leave the active-job scan intact: it holds
    # back retirement until release(), even after the GPU has signaled EOP.
    shared='''    uint32_t issued=fence_issued_;
    uint32_t r_ret[2]={ring(0)->lastSubmitted(),0};'''
    src=one(src,shared,'''    uint32_t r_ret[2]={ring(0)->lastSubmitted(),0};
    const uint32_t issued=ring_count_==1?r_ret[0]:fence_issued_;''')
    anchor='#include "NativeAdrenoSubmit.h"'
    src=one(src,anchor,anchor+'''
extern "C" void hesGmuPlanAsync(unsigned);
extern "C" bool hesGmuCanDefer();
extern "C" int hesGmuProgress(bool);''')
    issue='    status=preemption()?target->submitFramed(words,word_count,number,&value):target->submitFramed(words,word_count,&value);'
    clients=(os.getenv('HES_BALDUR_DESKTOP')=='1' and os.getenv('HES_DAILY')=='1'
             and os.getenv('HES_GMU_YIELD')!='1' and os.getenv('HES_GUARDED_SCANOUT')=='1'
             and os.getenv('HES_BALDUR_DVFS')!='1')
    if clients:
        policy=Path(__file__).with_name('HesAsyncClient.h').read_text().replace('#pragma once','')
        src=one(src,anchor,anchor+'\n'+policy+'''
extern "C" bool hesGmuPending();
extern "C" { unsigned hes_client_async_issued; }''')
    offer='''    // Keep WindowServer priority and its own cache/scanout semantics.
    // Applications only share the single completion slot, never WS identity.
    const bool hesClient=!is_ws && HesAsyncClient::eligible(next_owner_,scoped_imports,
        global_imports_.hasPartialAlias(),manifest,pending_manifest_);''' if clients else ''
    allowed='(is_ws || hesClient)' if clients else 'is_ws'
    count='''
    if(!status && hesClient && hesGmuPending())
        __atomic_fetch_add(&hes_client_async_issued,1u,__ATOMIC_RELAXED);''' if clients else ''
    src=one(src,issue,offer+'''
    // Arm only this fence, after resolution and publication. The ring can
    // still require a synchronous drain. Never defer a replay or a probe.
    hesGmuPlanAsync('''+allowed+''' && !preemption() && index==0 && hesGmuCanDefer()?number:0);
'''+issue+'''
    hesGmuPlanAsync(0);'''+count)
    if os.getenv('HES_MOTION_GPU')=='1':
        src='extern "C" void hesGmuTagWS(bool);\n'+src
        src=one(src,issue,'    hesGmuTagWS(is_ws);\n'+issue+'\n    hesGmuTagWS(false);')
    start='    const bool is_ws=next_is_ws_;next_is_ws_=false;'
    src=one(src,start,start+'''
    if(hesGmuProgress(true)<0)return poison();''')
    return src

def fence_wait(src):
    anchor='static bool fencePending(uint64_t fence)'
    src=one(src,anchor,Path(__file__).with_name('gmu_fence.inc').read_text()+
            '\nstatic bool fencePending(uint64_t fence,HesFenceWait &hesWait)')
    anchor='    const bool pending=hesGmuProgress(false)>=0 && g.submit->fencePending(uint32_t(fence));'
    src=one(src,anchor,anchor+'''
    if(pending && hesWait.allowed)hes_gmu_yield_locked(&hesWait,g.clock.now_us(g.clock.cookie));''')
    anchor='        const bool wake=timeout_us && g.interrupts && g.wake_by_interrupt && g.wake_lock;'
    src=one(src,anchor,anchor+'''
        HesFenceWait hesWait{began,timeout_us,hesWS && !wake && timeout_us>80};''')
    src=one(src,'            if(waited>=timeout_us || !fencePending(poll.fence)) {',
            '''            hesWait.yielded=false;
            if(waited>=timeout_us || !fencePending(poll.fence,hesWait)) {''')
    anchor='            native_adreno_wait_outer[2]=native_adreno_wait_outer[2]+1;'
    src=one(src,anchor,anchor+'''
            if(hesWait.yielded)continue;''')
    anchor='        if(waited>native_adreno_wait_outer[3])native_adreno_wait_outer[3]=waited;'
    return one(src,anchor,anchor+'\n        hesWait.publish();')

def fence_probe(src, allow_yield, single_poll=False):
    anchor='    const bool pending=g.submit->fencePending(uint32_t(fence));'
    if single_poll:
        if allow_yield:
            raise ValueError('cooperative waits need a live completion worker')
        src=one(src,'static bool fencePending(uint64_t fence)',
                    'static bool fencePending(uint64_t fence,uint64_t began,uint64_t elapsed,uint64_t budget,bool &napped)')
        src=one(src,'            if(waited>=timeout_us || !fencePending(poll.fence)) {','''            bool hesNapped=false;
            if(waited>=timeout_us || !fencePending(poll.fence,began,waited,!connection->kernel_ && !wake?timeout_us:0,hesNapped)) {''')
        src=one(src,anchor,'''    const int progress=hesGmuProgress(false);
    // Deferred::sample already checked this ring word and the HFI events.
    // On Waiting the word is still number-1. Every other fence, Ack and
    // retirement keeps the native path, including its acquire barrier.
    const bool waiting=!progress && fence==hesArmedFence && g.published &&
        !g.retire_in_flight && !g.submit->poisoned();
    if(waiting){
        hesLastProbeUs=began+elapsed;
        if(budget)napped=hesHfiIrq.sleep(uint32_t(fence),began,budget);
    }
    const bool pending=waiting || (progress>=0 && g.submit->fencePending(uint32_t(fence)));''')
        anchor='            native_adreno_wait_outer[2]=native_adreno_wait_outer[2]+1;'
        src=one(src,anchor,anchor+'''
            if(hesNapped)continue;
            if(hesWS && !wake && !polled && waited<30 && timeout_us>waited+5){
                IODelay(5);
                continue;
            }''')
    else:
        src=one(src,anchor,'''    const bool pending=hesGmuProgress(false)>=0 && g.submit->fencePending(uint32_t(fence));''')
        if allow_yield:
            src=fence_wait(src)
    # A wait can bypass the fast poll (including a zero timeout).
    anchor='\n                bool retiring_timeout=false;'
    return one(src,anchor,'\n                (void)hesGmuProgress(false);'+anchor)

def instrument_publish(src):
    cooperative=os.getenv('HES_GMU_YIELD')=='1'
    single_poll=not cooperative and os.getenv('HES_BALDUR_DESKTOP')=='1' and os.getenv('HES_DAILY')=='1'
    if single_poll:src='#define HES_GMU_SINGLE_POLL 1\n'+src
    anchor='#include <kern/thread_call.h>'
    src=one(src,anchor,anchor+'''
#ifdef HES_GMU_SINGLE_POLL
#include <IOKit/IOLocks.h>
#include <kern/sched_prim.h>
#endif
extern "C" int hesGmuProgress(bool);
extern "C" bool hesGmuPending();
extern "C" { uint64_t hes_async_stats[13]; }''')
    anchor='void fenceCall(thread_call_param_t,thread_call_param_t) {fencePass(false);}'
    worker=Path(__file__).with_name('gmu_worker.inc').read_text()
    if os.getenv('HES_WS_FENCE')=='1':
        if not single_poll or os.getenv('HES_GPU_PIPELINE','1')!='1':
            raise ValueError('HES compositor wake needs ordered asynchronous GMU completion')
        src='#include <IOKit/IOInterruptEventSource.h>\n'+src
        src=one(src,'void fencePass(bool periodic)\n{',
                'static void hesRetireReleased();\nvoid fencePass(bool periodic)\n{')
        src=one(src,'        g.retire_in_flight=false;\n        IOLockWakeup(g.lock,&g.retire_in_flight,false);',
                '''        g.retire_in_flight=false;
        hesRetireReleased();
        IOLockWakeup(g.lock,&g.retire_in_flight,false);''')
        worker=Path(__file__).with_name('producer_wake.inc').read_text()+'\n'+worker
        worker=one(worker,'    hesHfiIrq.finish(hesArmedFence,ack);',
                   '    hesHfiIrq.finish(hesArmedFence,ack);\n    hesNotifyProducer(ack);')
    worker=one(worker,'#include "HesAdmission.h"',Path(__file__).with_name('HesAdmission.h').read_text().replace('#pragma once',''))
    worker=one(worker,'#include "hfi_irq.inc"',Path(__file__).with_name('hfi_irq.inc').read_text())
    src=one(src,anchor,anchor+'\n'+worker)
    anchor='        g.fence_call=g.wake_lock?thread_call_allocate(fenceCall,nullptr):nullptr;'
    src=one(src,anchor,anchor+'''
        if(!hesCompletion)hesCompletion=thread_call_allocate(hesCompletionCall,nullptr);
        hes_record(hesCompletion?"MARK GMU ASYNC READY":"MARK GMU ASYNC SYNC_FALLBACK");''')
    src=fence_probe(src,cooperative,single_poll)
    declaration='const bool &live,NativeAdrenoUserClient *const &client,uint32_t method,'
    src=one(src,declaration,'bool display,'+declaration)
    arguments='connection->live_,connection->core_,method,'
    if src.count(arguments)!=src.count('status=dispatchWithScanoutWait(') or arguments not in src:
        raise ValueError('unexpected producer admission arguments')
    src=src.replace(arguments,'hesWS,'+arguments)
    anchor='        if(!live || !client)return kIOReturnNotReady;'
    src=one(src,anchor,'''        if((method==NativeAdrenoMethodSubmit || method==NativeAdrenoMethodSubmitManifest ||
            method==NativeAdrenoMethodSubmitManifestFlex) && !hesWaitForProducer(live,display))return kIOReturnNotReady;
'''+anchor)
    if os.getenv('HES_MOTION_GPU')=='1':
        # Only the admitted producer owns g.lock across this check and
        # dispatch. Never run a firmware command from an IRQ or a retire
        # callback. The sampler retains its original retry on a miss.
        src='''extern "C" unsigned hes_gpu_take_motion();
extern "C" bool hesGmuUiVote(unsigned);
'''+src
        src=one(src,anchor,anchor+'''
        if(display && (method==NativeAdrenoMethodSubmit || method==NativeAdrenoMethodSubmitManifest ||
                       method==NativeAdrenoMethodSubmitManifestFlex) &&
           g.published && g.submit && !g.retire_in_flight && !hesGmuPending() &&
           !g.submit->poisoned()){
            const unsigned mode=hes_gpu_take_motion();
            if(mode)(void)hesGmuUiVote(mode);
        }''')
    anchor='        status=core_->releaseAll(&g.clock,2000000);'
    src=one(src,anchor,'''        status=hesGmuProgress(true)<0?kIOReturnNotReady:core_->releaseAll(&g.clock,2000000);''')
    src=one(src,'!g.retire_in_flight && hesGmuUiVote(mode)',
            '!g.retire_in_flight && !hesGmuPending() && hesGmuUiVote(mode)')
    if 'unsigned hes_scanout_claim(' in src:
        anchor='const bool empty=g.published && g.submit && g.wake_lock && !g.retire_in_flight &&'
        src=one(src,anchor,anchor+' !hesGmuPending() &&')
        anchor='    unsigned rc=HesScanoutGuard::InFlight;'
        src=one(src,anchor,anchor+'''
    if(hesGmuProgress(false)<0){IOLockUnlock(g.lock);return rc;}''')
    # Clock only the compositor. These spans can overlap on different threads.
    anchor='    const bool hesWS=!connection->kernel_ && isRenderServer(connection->name_,sizeof(connection->name_));'
    src=one(src,anchor,anchor+'''
    const auto hesBegin=hesWS && (is_submit || method==NativeAdrenoMethodWaitFence)?mach_absolute_time():0;''')
    anchor='        if(hesWS && is_submit)hesWSCount(1);'
    src=one(src,anchor,anchor+'''
        if(hesBegin && is_submit)__atomic_fetch_add(hes_async_stats+8,mach_absolute_time()-hesBegin,__ATOMIC_RELAXED);''')
    anchor='    if(hesWS && is_submit)hesWSCount(2);'
    src=one(src,anchor,'''    if(hesBegin){
        __atomic_fetch_add(hes_async_stats+(is_submit?4:5),mach_absolute_time()-hesBegin,__ATOMIC_RELAXED);
        if(!is_submit)__atomic_fetch_add(hes_async_stats+6,1ull,__ATOMIC_RELAXED);
    }
'''+anchor)
    return src
