"""HES-only wiring. The VM, GPU and presenter all use the same resolved writer set."""
import os
from pathlib import Path

HERE = Path(__file__).resolve().parent
INCLUDE = f'#include "{HERE / "HesScanoutGuard.h"}"\n'
if os.getenv('HES_QUEUED_SCANOUT')=='1':
    if os.getenv('HES_WS_FENCE')!='1' or os.getenv('HES_GPU_PIPELINE','1')!='1':
        raise ValueError('queued scanout needs the ordered compositor fence profile')
    INCLUDE = '#define HES_QUEUED_SCANOUT 1\n'+INCLUDE
AUDIT = f'#include "{HERE / "HesScanoutAudit.h"}"\n'


def audit_enabled():
    return (os.getenv('HES_DAILY')=='1' and os.getenv('HES_BALDUR_DESKTOP')=='1'
            and os.getenv('HES_GUARDED_SCANOUT')=='1' and os.getenv('HES_BALDUR_DVFS')!='1')


def private_blit(publish):
    """Use the same physical validation, pool exclusion and cache query as a task import."""
    memory = (HERE.parents[1]/'upstream/drivers/Adreno740/NativeAdrenoMemory.cpp').read_text()
    start = memory.index('    out->stage=16;', memory.index('NativeAdrenoMemory::prepareImport('))
    walk = memory[start:memory.index('\n}', start)]
    assert all(token in walk for token in ('NativeAdrenoPoolContains(', 'NativeAdrenoPagesUncached(',
                                           'getPhysicalSegment(', 'read_only=read_only'))
    block = one((HERE/'scanout_blit.inc').read_text(), '    // HES_PREPARED_SPANS', walk)
    return publish + f'\n#include "{HERE / "HesScanoutBlit.h"}"\n' + block


def one(body, old, new):
    if body.count(old) != 1:
        raise ValueError(f'guarded scanout anchor: {old!r}')
    return body.replace(old, new)


def instrument_vm(vm):
    # Inject before maintenance or a hardware issue. submit() unwinds its
    # retained job handles on a publish error. Inspect the final alias closure.
    anchor = '    if(!resolved || !resolved->complete || !maintainScoped())return publishMapped();'
    finish = '        if(resolved->count)hesScanout.checkedManifest();\n' if audit_enabled() else ''
    vm = one(vm, anchor, '''    hesScanout.begin();
    if(!resolved || !resolved->complete || !resolved->has_manifest || resolved->reasons){
        if(!hesScanout.unknown())return kIOReturnBusy;
    }else{
        for(unsigned i=0;i<resolved->count;i++){
            const auto &w=resolved->entries[i];
            if(!(w.access&2))continue;
            const Mapping *m=find(w.vm_handle);
            if(!m || !m->memory){
                if(!hesScanout.unknown())return kIOReturnBusy;
                break;
            }
            if(!hesScanout.writer(*m->memory,is_ws && HesScanoutGuard::fullWrite(
                    m->memory->bytes(),w.offset_pages,w.page_count)))return kIOReturnBusy;
        }
''' + finish + '''    }
''' + anchor)
    scoped = '    if((import_count && !import_handles) || (gpu_write_count && !gpu_write_handles))return kIOReturnBadArgument;'
    vm = one(vm, scoped, scoped + '''
    hesScanout.begin();
    if(!hesScanout.unknown())return kIOReturnBusy;''')
    return INCLUDE + vm


def instrument_submit(submit):
    commit = '        job->ring,value,recovery_epoch_,hesDraw);'
    if audit_enabled():
        # The original history and global surface counters stay conservative.
        # Re-establish only the one proven full target after the unknown write.
        submit = AUDIT + 'HesScanoutAudit hesScanoutAudit{};\n' + one(submit, commit, commit + '''
    const auto *hesTarget=(!hesComplete && is_ws && job->writes_complete && !scoped_imports)?
        hesScanoutAudit.writer(hesScanout,*this,job->writes,job->write_count):nullptr;
    if(hesTarget)hesSurfaceHistory.record(hesTarget,1,true,job->ring,value,recovery_epoch_);
    hesScanout.issued(hesComplete || hesTarget,job->ring,value,recovery_epoch_);''')
    else:
        submit = one(submit, commit, commit + '''
    hesScanout.issued(hesComplete,job->ring,value,recovery_epoch_);''')
    reset = '    hesSurfaceHistory.reset(recovery_epoch_);'
    submit = one(submit, reset, reset + '\n    hesScanout.resetProof();')
    return INCLUDE + 'HesScanoutGuard hesScanout{};\n' + submit


def instrument_client(client):
    anchor = '    if(manifest && blocked_scanout_surface_)return kIOReturnBusy;'
    client = one(client, anchor, '''    if(!manifest)blocked_scanout_surface_=0;
    hesScanout.blocked=0;
''' + anchor)
    anchor = '    if(status)return nativeAdrenoSubmitRejected(status,NativeAdrenoSubmitBackend,'
    client = one(client, anchor, '''    if(status==kIOReturnBusy && hesScanout.blocked){
        blocked_scanout_surface_=hesScanout.blocked;
        return status;
    }
''' + anchor)
    anchor = '       (method==NativeAdrenoMethodSubmitManifest || method==NativeAdrenoMethodSubmitManifestFlex))'
    return INCLUDE + one(client, anchor, anchor.replace('(method==', '(method==NativeAdrenoMethodSubmit || method==', 1))


def instrument_publish(publish):
    wait = 'static IOReturn dispatchWithScanoutWait('
    start = publish.index(wait)
    end = publish.index('static IOReturn runCore(', start)
    block = publish[start:end]
    if block.count('native_adreno_scanout_busy(key)') != 2:
        raise ValueError('scanout wait predicate')
    block = block.replace('native_adreno_scanout_busy(key)', 'hesScanoutBusy(key)')
    # Adreno740 5541832 / f91b71b. A HES blank does not cancel a lease,
    # so keep the ordinary deadline and revalidate the actual generation.
    block = one(block, wait, wait + 'uint64_t &deadline,')
    block = one(block, '    uint64_t deadline=0;\n', '')
    block = one(block, '(method!=NativeAdrenoMethodSubmitManifest &&',
                '(method!=NativeAdrenoMethodSubmit && method!=NativeAdrenoMethodSubmitManifest &&')
    anchor = '        if(!key || !g.wake_lock)return rc;'
    # Only the conflicting submit schedules eviction. This call arms an
    # independent timer. No direct display callback runs inside g.lock.
    block = one(block, anchor, anchor + '''
        if(deadline && mach_absolute_time()>=deadline){
            __atomic_fetch_add(native_adreno_scanout_waits+2,1u,__ATOMIC_RELAXED);
            return kIOReturnTimeout;
        }
        if(key&HesScanoutGuard::Tag){
            auto *timer=static_cast<IOTimerEventSource *>(hesScanout.timer);
            if(!timer || timer->setTimeoutMS(1)!=kIOReturnSuccess)return rc;
        }''')
    block = one(block, '        const bool busy=hesScanoutBusy(key);',
                '        const bool timedBusy=hesScanoutBusy(key);')
    block = one(block, '        __atomic_fetch_add(stats+(busy?2:1),1u,__ATOMIC_RELAXED);',
                '''        // The owner can release or replace this slot during lockTimed.
        // Never consult the old client across a sleep.
        if(!live || client==nullptr)return kIOReturnNotReady;
        const bool busy=timedBusy && hesScanoutBusy(key);
        __atomic_fetch_add(stats+(busy?2:1),1u,__ATOMIC_RELAXED);''')
    publish = publish[:start] + (HERE/'scanout_lease.inc').read_text() + block + publish[end:]
    if audit_enabled():
        check = '        else rc=hesScanout.claim(slot,ptes,n,info.recovery_epoch,info.global_submitted,'
        publish = AUDIT + one(publish, check, '''        // The page audit cannot admit an unfinished writer. Check
        // the same ring fence as claim() before constructing 6480 leaves.
        // This is a negative hint only. A retry repeats every check.
        else if(int32_t(info.ring_done[proof.ring]-proof.fence)<0)
            rc=HesScanoutGuard::InFlight;
        else if(g.submit->hasPartialImportedAlias() && !hesScanoutAudit.isolated(proof,*g.submit))
            rc=HesScanoutGuard::Alias;
''' + check)
    entry = '        status=dispatchWithScanoutWait(connection->live_,connection->core_,'
    publish = one(publish, entry, '''        uint64_t hesScanoutDeadline=0;
        status=dispatchWithScanoutWait(hesScanoutDeadline,connection->live_,connection->core_,''')
    # Preserve the same budget across all retire retries in this external
    # method. Free and close retain their original lifetime guarantees.
    publish = one(publish, '''                waitRetireIdleLocked();
                if(connection->live_) {''', '''                if(is_submit && hesScanoutDeadline){
                    if(!waitRetireIdleLockedDeadline(hesScanoutDeadline)){
                        status=connection->live_?kIOReturnTimeout:kIOReturnNotReady;
                        break;
                    }
                }else waitRetireIdleLocked();
                if(connection->live_) {''')
    retry = '                    status=connection->core_->dispatch(method,input,input_size,output,output_size,&g.clock);'
    publish = one(publish, retry, '''                    status=dispatchWithScanoutWait(hesScanoutDeadline,connection->live_,connection->core_,method,
                        input,input_size,output,output_size,lockWait);''')
    return INCLUDE + one(publish, '#include <IOKit/IOLib.h>', '#include <IOKit/IOLib.h>\n#include <IOKit/IOTimerEventSource.h>')
