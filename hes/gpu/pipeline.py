"""Three ordered inline issues for the HES single-context daily renderer."""
import os
from pathlib import Path


def enabled():
    return (all(os.getenv(k)=='1' for k in ('HES_EDGE_INPUT','HES_BALDUR_DESKTOP','HES_DAILY',
                'HES_GUARDED_SCANOUT','HES_ASYNC_GMU','HES_HWSCHED_RENDER'))
            and os.getenv('HES_GMU_YIELD')!='1' and os.getenv('HES_BALDUR_DVFS')!='1'
            and os.getenv('HES_GPU_PIPELINE','1')=='1')


def one(src,old,new):
    if src.count(old)!=1:
        raise ValueError('GPU pipeline anchor changed at '+old[:80])
    return src.replace(old,new)


flags='''extern "C" {
extern bool hesTryFollow,hesRetryFollow,hesScopedOnly;
extern unsigned hesFollowClass;
}
'''
scope=Path(__file__).with_name('HesImportScope.h').resolve()


def client(src):
    # The device index spans every VM. Keep the map line intact for the
    # subsequent owned_wc transform. The lock covers both operations.
    for op in ('Map','Unmap'):
        a='if(entry->memory.imported())submit_->trackImportedSurface'+op+'(&entry->memory);'
        pad='    ' if op=='Map' else '        '
        src=one(src,pad+a,pad+'if(entry->memory.imported())hesImportsChanged();\n'+pad+a)
    src='extern "C" void hesImportsChanged();\n'+src
    # The public wait_fence path can depend on the head. Re-enter through
    # regular ticket admission and let the IRQ worker run outside g.lock.
    a='    if(request->wait_fence) {'
    src=one(src,a,a+'''
        if(hesTryFollow){hesRetryFollow=true;return kIOReturnBusy;}''')
    a='    if(status==kIOReturnBusy && hesScanout.blocked){'
    return flags+one(src,a,'''    if(status==kIOReturnBusy && hesRetryFollow)return status;
'''+a)+'''
// Same role source as NativeAdrenoUserClient::submitPriority(). Unknown
// and compatibility roles keep normal service. Denials stay in the driver.
extern "C" bool hesBackgroundSubmit(){
    const auto role=task_get_gpu_role(current_task());
    return role==PRIO_DARWIN_GPU_BACKGROUND || role==PRIO_DARWIN_GPU_UTILITY;
}
'''


def vm(src):
    # The native resolver has already synchronized its care list. Reject
    # whole-VM publication and write-combine remapping before taking any
    # references. No CPU cache operation may race an earlier GPU writer.
    a='#include "NativeAdrenoVm.h"'
    src=one(src,a,a+'\n#include "NativeAdrenoGlobalImportIndex.h"\n#include "'+str(scope)+'"')
    # Run the job-local check after all self aliases and alias peers have
    # been expanded. The fast path without peers also passes this point.
    src=one(src,'        if(!peers)return;\n        for(uint32_t ei=0;ei<orig_count && resolved->complete;++ei) {',
        '        if(peers)for(uint32_t ei=0;ei<orig_count && resolved->complete;++ei) {')
    end=src.index('\n}',src.index('void NativeAdrenoVm::obs3AuditSubmit('))
    src=src[:end]+'''
    if(hesTryFollow && hesScopedOnly && maintainScoped() && !alias_degraded_ && !imported_aliases_owned_){
        hesImportScope.comparison.compare(*resolved,[&](uint64_t h){return find(h);});
    }
    // An ineligible follower returns Busy before any publication. The
    // regular retry must audit the then-current imports, not this snapshot.
    if(hesTryFollow && (!hesScopedOnly || !hesImportScope.comparison.passed ||
       (hesImportScope.firstNew && !hesImportScope.privateGrowth)))return;
    if(hesImportScope.index && maintainScoped() && !alias_degraded_ && !imported_aliases_owned_){
        hesImportScope.inspect(*resolved,!imported_count_,hesScanoutAudit,[&](uint64_t handle){
            const auto *m=find(handle);
            // A partially torn down mapping cannot supply a stable
            // identity. Handles are monotonic within a VM and imported
            // spans remain wired until the locked unmap invalidation.
            return m && m->handle==handle && m->memory && m->spans &&
                m->spans==m->mapped_spans && m->memory->backed() &&
                !m->memory->quarantined()?m->memory:nullptr;
        },&hesImportProofs,ttbr0());
    }'''+src[end:]
    a='    if(alias_degraded_ || imported_aliases_owned_>0) {'
    src=one(src,a,'''    static_assert(WorkAny==HesPipelinePolicy::WorkMask,"VM maintenance flags changed");
    hesImportScope.comparison.observe(mode());
    if(hesTryFollow){
        hesScopedOnly=maintainScoped() && !reassert_count_ && !alias_degraded_ &&
            !imported_aliases_owned_ && resolved->complete;
        for(size_t i=0;hesScopedOnly && i<care_count_;++i){
            const auto &m=mappings_[care_[i]];
            if((m.work&WorkSubmit) && (!m.memory || !m.memory->imported()))hesScopedOnly=false;
        }
        for(unsigned i=0;hesScopedOnly && i<resolved->count;++i){
            const auto *m=find(resolved->entries[i].vm_handle);
            if(!m || !m->memory || (!m->memory->imported() &&
               !(hesImportScope.comparison.exact &&
                 HesPipelinePolicy::privateMapping(m,resolved->entries[i].vm_handle))))hesScopedOnly=false;
        }
        if(hesScopedOnly && hesImportScope.firstNew){
            hesImportScope.privateGrowth=HesPipelinePolicy::privateGrowth(
                hesImportScope.firstNew,nextHandle(),[&](uint64_t handle){
                    return find(handle);
                },hesImportScope.comparison.exact);
        }
    }
'''+a)
    start=src.index('void NativeAdrenoVm::obs3AuditSubmit(')
    end=src.index('\n}',start)
    audit=src[start:end]
    if audit.count('find(')!=6:
        raise ValueError('HES VM audit lookup paths changed')
    audit=audit.replace('find(', 'hesFind(')
    point='    if(!resolved)return;'
    audit=one(audit,point,point+'''
    HesAuditMappings<Mapping> hesMappings{};
    const auto hesFind=[&](uint64_t h){
        return hesMappings.get(h,[&](uint64_t key){return find(key);});
    };''')
    return flags+src[:start]+audit+src[end:]


def submit(src):
    src=one(src,'    global_imports_.release();',
            '    hesImportsChanged();\n    global_imports_.release();')
    if os.getenv('HES_CLIENT_PRESENT')=='1':
        # Do not upgrade writes_complete, change the global history or let
        # an unrelated client's submit create a new WindowServer proof.
        src=one(src,'hesScanout.issued(hesComplete || hesTarget,job->ring,value,recovery_epoch_);',
            '''hesScanout.issued(hesComplete || hesTarget,job->ring,value,recovery_epoch_,
        !is_ws && !scoped_imports && !preemption() && ring_count_==1 && !job->ring &&
        hesMixed && hesIsolated && job->writes_complete && !global_imports_.degraded()
#ifdef HES_QUEUED_SCANOUT
        ,!scoped_imports && !preemption() && ring_count_==1 && !job->ring &&
         job->writes_complete && !global_imports_.degraded() && (!hesMixed || hesIsolated),
         hesTarget!=nullptr
#endif
        );''')
        if os.getenv('HES_UI_PASSES')=='1':
            # Keep all normal fences, physical write checks, job-global
            # history and preemption rules. Only the guard's short tail is
            # eligible. Never use this to admit a new outstanding GPU job.
            a='    hesScanout.issued(hesComplete || hesTarget,job->ring,value,recovery_epoch_,'
            src=one(src,a,'''    const bool hesWsTail=is_ws && hesMixed && !scoped_imports &&
        !preemption() && ring_count_==1 && !job->ring && job->writes_complete &&
        !global_imports_.degraded() && (!hesScanout.draft || (hesTarget && !hesIsolated)) &&
        hesScanoutAudit.retainedIsolated(hesScanout,*this,value,recovery_epoch_,hesTarget!=nullptr);
'''+a)
            src=one(src,'        !is_ws && !scoped_imports && !preemption() && ring_count_==1 && !job->ring &&\n'
                    '        hesMixed && hesIsolated && job->writes_complete && !global_imports_.degraded()',
                    '''        (hesWsTail && !hesScanout.draft) ||
        (!is_ws && !scoped_imports && !preemption() && ring_count_==1 && !job->ring &&
         hesMixed && hesIsolated && job->writes_complete && !global_imports_.degraded())''')
            src=one(src,'&& (!hesMixed || hesIsolated),\n         hesTarget!=nullptr',
                    '&& (!hesMixed || hesIsolated || hesWsTail),\n         hesTarget!=nullptr')
    a='#include "NativeAdrenoSubmit.h"'
    src=one(src,a,a+'\n#include "'+str(scope)+'"\n'+flags+'''
HesImportScope hesImportScope{};
HesImportProofs hesImportProofs{};
static HesPipelinePolicy::ImportWindow hesIssued{};
extern "C" void hesImportsChanged(){
    hesImportProofs.invalidate();
    if(hesImportProofs.epoch==1)hesIssued.clear();
    hesScanoutAudit.importsChanged();
}
extern "C" bool hesGmuRoom(int,bool);
extern "C" unsigned hesGmuPrior(unsigned,uint64_t);
extern "C" void hesGmuPermit(unsigned,int,bool);
extern "C" void hesGmuPlanFollow(unsigned);''')
    a='    if(hesGmuProgress(true)<0)return poison();'
    src=one(src,a,'''    const int hesState=hesGmuProgress(!hesTryFollow);
    if(hesState<0)return poison();
    const bool hesFollow=hesTryFollow && !hesState;
    if(!hesFollow)hesTryFollow=false;''')
    a='    if(!job)return hasAnyRetiring()?kIOReturnBusy:kIOReturnNoMemory;'
    src=one(src,a,a+'''
    const bool hesMixed=global_imports_.hasPartialAlias();
    bool hesIsolated=false,hesPrivate=false,hesAdded=false;
    HesPipelinePolicy::Comparison hesCompare{};
    uint64_t hesFirstNew=0;
    auto hesResolve=[&](){
        // The VM callback is synchronous. Never retain its memory pointers
        // through publication, a context change, or a lock drop.
        const bool audit=manifest && manifest->has_manifest && manifest->complete &&
            !manifest->reasons && (hesMixed || (!is_ws && !manifest->count));
        hesImportScope={audit?&global_imports_:nullptr,false,false};
        hesImportScope.firstNew=hesFirstNew;
        hesImportScope.comparison=hesCompare;
        vm_->obs3AuditSubmit(manifest,&pending_manifest_,next_owner_,is_ws);
        hesIsolated=hesImportScope.clear;
        hesPrivate=hesImportScope.privateOnly;
        hesAdded=hesImportScope.privateGrowth;
        hesCompare=hesImportScope.comparison;
        hesImportScope={};
    };
    if(hesFollow){
        // No IB hold, cache maintenance or firmware issue yet. An uncertain
        // request goes back to the ordinary bounded producer wait exactly once.
        const auto last=ring(0)->lastSubmitted();
        const auto depth=hesGmuPrior(last,vm->ttbr0());
        bool safe=depth && depth<=2 && last>=depth && !preemption() && ring_count_==1 &&
            !scoped_imports && table_vm_==vm && queue && count<=82 && hesGmuCanDefer() &&
            hesGmuRoom(next_owner_,is_ws) && !global_imports_.degraded() &&
            manifest && HesPipelinePolicy::complete(*manifest);
        unsigned refusal=0;
        if(safe)refusal=1;
        for(unsigned i=0;safe && i<depth;++i){
            const auto *prior=find(last-i);
            safe=prior && !prior->retiring && !prior->ring && !prior->replays &&
                !prior->scoped_imports && prior->queue==queue && prior->vm==vm &&
                prior->context==ring(0)->context() && prior->owner==next_owner_ && prior->is_ws==is_ws;
            if(safe){
                hesCompare.prior[i]=&prior->manifest;
                hesCompare.cachedMode[i]=hesIssued.modeAt(last-i,vm->ttbr0(),recovery_epoch_,hesImportProofs.epoch);
            }
            if(safe && prior->vm_next!=vm->nextHandle()){
                // New private BOs need no publication. Only the desktop may
                // use this exception, and only after rechecking every handle
                // from the oldest outstanding job through this snapshot.
                if(!is_ws || !prior->vm_next || prior->vm_next>vm->nextHandle()){
                    refusal=2;
                    safe=false;
                }else if(!hesFirstNew || prior->vm_next<hesFirstNew)hesFirstNew=prior->vm_next;
            }
        }
        if(safe){
            hesScopedOnly=false;
            hesCompare.desktop=is_ws;
            hesResolve();
            refusal=3;
            safe=hesScopedOnly && HesPipelinePolicy::complete(pending_manifest_);
            if(safe && hesFirstNew && !hesAdded){refusal=2;safe=false;}
        }
        if(safe){
            refusal=4;
            safe=hesCompare.passed;
            if(safe && hesMixed && !hesIsolated){refusal=3;safe=false;}
        }
        if(!safe){
            hesFollowClass=refusal;
            hesRetryFollow=true;
            return kIOReturnBusy;
        }
    }''')
    a='        vm_->obs3AuditSubmit(manifest,&pending_manifest_,next_owner_,is_ws);\n        status=vm_->publishMappedScoped'
    src=one(src,a,'        if(!hesFollow)hesResolve();\n        status=vm_->publishMappedScoped')
    src=one(src,'global_imports_.hasPartialAlias(),manifest,pending_manifest_);',
        'hesMixed && !hesIsolated && !hesPrivate,manifest,pending_manifest_,hesPrivate);')
    a='    status=preemption()?target->submitFramed(words,word_count,number,&value):target->submitFramed(words,word_count,&value);'
    return one(src,a,'''    hesGmuPlanFollow(hesFollow?number:0);
'''+a+'''
    hesGmuPlanFollow(0);
    if(!status && !preemption() && !index)
        hesIssued.record(value,vm->ttbr0(),recovery_epoch_,hesImportProofs.epoch,hesCompare.mode);
    if(!status && hesFollow && is_ws && (hesAdded || hesCompare.ranged))
        hesFollowClass=hesCompare.ranged?7:6;
    if(!status && hesGmuPending() && (is_ws || hesClient) && !preemption() && !index &&
       word_count<=4*82 && queue && !scoped_imports && (!hesMixed || hesIsolated) &&
       HesPipelinePolicy::complete(pending_manifest_))
        hesGmuPermit(number,next_owner_,is_ws);
    if(!status && !is_ws && next_owner_>1 && !scoped_imports){
        static unsigned total,invalid,empty,mixed,isolated,owned,offered,issued;
        invalid+=!manifest || !manifest->has_manifest || !manifest->complete ||
            manifest->reasons || !pending_manifest_.complete || pending_manifest_.reasons;
        empty+=pending_manifest_.complete && !pending_manifest_.count;
        mixed+=hesMixed;
        isolated+=hesIsolated;
        owned+=hesPrivate;
        offered+=hesClient;
        issued+=hesClient && hesGmuPending();
        if(!(++total&511u)){
            char line[94];
            snprintf(line,sizeof line,"MARK GMU PATH %x %x %x %x %x %x %x %x",
                     total,invalid,empty,mixed,isolated,owned,offered,issued);
            hes_record(line);
            if(!(total&2047u)){
                const auto &p=hesImportProofs;
                const int n=snprintf(line,sizeof line,"MARK GMU MAP %x %llx/%llx/%llx/%llx",total,
                         (unsigned long long)p.hits,(unsigned long long)p.walks,
                         (unsigned long long)p.saved,(unsigned long long)hesScanoutAudit.reused);
                if(n>0 && unsigned(n)+19<=sizeof line)
                    snprintf(line+n,sizeof line-unsigned(n)," i%llx",(unsigned long long)p.identityHits);
                hes_record(line);
            }
        }
    }''')


def publish(src):
    # The retry flag is private to one dispatch under g.lock. Clear it
    # before any drop of that lock, including a scanout lease wait.
    a='static IOReturn dispatchWithScanoutWait('
    pos=src.index('    for(;;) {',src.index(a))
    src=src[:pos]+'''    bool allowFollow=method==NativeAdrenoMethodSubmitManifest ||
        method==NativeAdrenoMethodSubmitManifestFlex;
    static unsigned calls[2],busy[2],tried[2],fallback[2];
    static unsigned hesWsFollow[8];
    static unsigned backgroundCalls,backgroundBusy;
    const unsigned role=unsigned(display);
    const bool background=allowFollow && !display && hesBackgroundSubmit();
    if(allowFollow){
        busy[role]+=hesGmuPending();
        if(background){++backgroundCalls;backgroundBusy+=hesGmuPending();}
        if(!(++calls[role]&511)){
            char message[94];
            const int n=snprintf(message,sizeof message,"MARK GMU ROOM ws=%u calls=%u busy=%u try=%u back=%u",
                role,calls[role],busy[role],tried[role],fallback[role]);
            if(!display && n>0 && unsigned(n)+20<sizeof message)
                snprintf(message+n,sizeof message-unsigned(n)," b%x/%x",backgroundCalls,backgroundBusy);
            hes_record(message);
            if(display){
                const auto *s=hesWsFollow;
                const int len=snprintf(message,sizeof message,"MARK GMU CHAIN %x %x/%x/%x/%x/%x/%x/%x/%x",
                         calls[role],s[0],s[1],s[2],s[3],s[4],s[5],s[6],s[7]);
                if(len>0 && unsigned(len)<sizeof message)hes_record(message);
            }
        }
    }
'''+src[pos:]
    a='!hesWaitForProducer(live,display)'
    src=one(src,a,'!hesWaitForProducer(live,display,allowFollow,background)')
    a='        const IOReturn rc=client->dispatch(method,input,inputSize,output,outputSize,&g.clock);'
    src=one(src,a,'''        hesTryFollow=allowFollow && hesGmuPending();
        tried[role]+=hesTryFollow;
        hesRetryFollow=false;
        hesFollowClass=5; // explicit wait_fence before entering submit
'''+a+'''
        if(display && hesTryFollow && !rc && (hesFollowClass==6 || hesFollowClass==7))
            ++hesWsFollow[hesFollowClass];
        hesTryFollow=false;
        if(hesRetryFollow){
            hesRetryFollow=false;
            if(rc==kIOReturnBusy && allowFollow){
                if(display && hesFollowClass<6)++hesWsFollow[hesFollowClass];
                ++fallback[role];allowFollow=false;continue;
            }
        }''')
    src=one(src,'fence==hesArmedFence && g.published','hesGmuTracks(uint32_t(fence)) && g.published')
    src=one(src,'hesHfiIrq.sleep(uint32_t(fence),began,budget)','hesHfiIrq.sleep(hesArmedFence,began,budget)')
    return '''#define HES_GPU_PIPELINE 1
extern "C" {
bool hesTryFollow,hesRetryFollow,hesScopedOnly;
unsigned hesFollowClass;
bool hesGmuRoom(int,bool);
bool hesGmuTracks(unsigned);
bool hesBackgroundSubmit();
}
'''+src
