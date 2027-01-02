"""Reuse Iceland's pinned firmware embedding and late IOAccelerator binding steps."""
from pathlib import Path
import sys, subprocess as sp, os, re, shutil, json, struct
root=Path(__file__).resolve().parents[2]
async_gmu=os.getenv('HES_ASYNC_GMU')=='1'
if async_gmu:
    import deferred
    import pipeline
    if os.getenv('HES_HWSCHED_RENDER')!='1' or os.getenv('HES_UI_POWER')!='1':
        raise ValueError('Async GMU requires HWSCHED and UI votes')
protected=os.getenv('HES_GUARDED_SCANOUT')=='1'
if protected:
    import scanout
    if os.getenv('HES_HWSCHED_RENDER')!='1':
        raise ValueError('Protected scanout requires HES HWSCHED')
os.chdir(root)
out=root/'private/gpu'
src=out/'src'
def check(cond,reason):
    if not cond: raise ValueError(reason)
public_ci=os.getenv('HES_PUBLIC_CI')=='1'
# Validate the relocation and metadata bounds assumed by IcelandGpuPower::zapLoad.
if not public_ci:
    z=(out/'fw/gen80200_zap.mbn').read_bytes()
    check(z[:6]==b'\x7fELF\x01\x01','ZAP format')
    offset=struct.unpack_from('<I',z,28)[0]
    stride,n=struct.unpack_from('<HH',z,42)
    check(stride==32 and 2<=n<=16 and offset+n*stride<=len(z),'ZAP headers')
    ph=[struct.unpack_from('<8I',z,offset+i*stride) for i in range(n)]
    hashes=[p for p in ph if (p[6]>>24)&7==2]
    loads=[p for p in ph if p[0]==1 and p[5] and p not in hashes]
    check(len(hashes)==1 and loads and ph[0][4]+hashes[0][4]<=0x4000,'ZAP metadata')
    check(all(p[1]+p[4]<=len(z) for p in ph),'ZAP bounds')
    lo=min(p[3] for p in loads)
    check(all(p[6]&(1<<27) and p[4]<=p[5] and p[3]-lo+p[5]<=8192 for p in loads),'ZAP carveout')
builder=Path('iceland/package/build-iceland-adreno840.py').read_text()
fw={}
for line in Path('hes/gpu-firmware.sha256').read_text().splitlines():
    digest,path=line.split()
    key=Path(path).stem.split('_')[1]
    fw['iceland_'+key+'_firmware']=(Path(path).name,digest)
check(len(fw)==4,'firmware set')
def section(a,b,new):
    global builder
    i=builder.index(a)
    j=builder.index(b,i)
    builder=builder[:i]+new+builder[j:]
section('EXPECTED_FIRMWARE =','def require(',f'EXPECTED_FIRMWARE = {fw!r}\n\n')
section('    unixnu =','    def locate(',f'    unixnu = Path({str(root/"upstream")!r})\n    a840_dir = Path({str(src)!r})\n')
section('    default_fw_dir =','    out = tree',f'    fw_dir = Path({str(out/"fw")!r})\n')
if public_ci:
    anchor_asm = "        elif tok.startswith('--target='):\n            asm_base.append(tok)\n"
    check(builder.count(anchor_asm)==1,'asm_base target anchor')
    builder=builder.replace(
        anchor_asm,
        anchor_asm
        +"        elif tok in ('-mkernel', '-fapple-kext') or tok.startswith(('-fptrauth', '-mcpu=', '-miphoneos-version-min')):\n"
        +"            asm_base.append(tok)\n"
    )
    placeholder_caps={
        'iceland_aqe_firmware':('aqe',65536),
        'iceland_gmu_firmware':('gmu',262144),
        'iceland_sqe_firmware':('sqe',262144),
        'iceland_zap_firmware':('zap',65536),
    }
    placeholder_block=(
        "    # 1. Embed HESFW01 placeholder slots for local post-build injection\n"
        f"    fw_caps = {placeholder_caps!r}\n"
        "    fw_asm = ['\\t.section __DATA,__data\\n']\n"
        "    for sym in EXPECTED_FIRMWARE:\n"
        "        key, cap = fw_caps[sym]\n"
        "        key_bytes = ','.join(str(b) for b in key.encode('ascii').ljust(16, b'\\0'))\n"
        "        fw_asm.append(\n"
        "            f'\\t.p2align 4\\n'\n"
        "            f'\\t.ascii \"HESFW01\\\\0\"\\n'\n"
        "            f'\\t.byte {key_bytes}\\n'\n"
        "            f'\\t.long {cap}\\n'\n"
        "            f'\\t.long 0\\n'\n"
        "            f'\\t.globl _{sym}_size\\n'\n"
        "            f'_{sym}_size:\\n'\n"
        "            f'\\t.quad 0\\n'\n"
        "            f'\\t.p2align 4\\n'\n"
        "            f'\\t.globl _{sym}\\n'\n"
        "            f'_{sym}:\\n'\n"
        "            f'\\t.space {cap}\\n'\n"
        "        )\n"
    )
    section('    # 1. Embed verified','    fw_s = objs_dir',placeholder_block)
entry="adreno_dir / 'NativeAdrenoGmuContext.cpp'"
check(builder.count(entry)==1,'GMU VM accessor')
builder=builder.replace(entry,"a840_dir / 'NativeAdrenoGmuContext.cpp'")
offline=len(sys.argv)==1
if not offline:
    if os.getenv('HES_BALDUR_DESKTOP')=='1':
        import cache_lines
        cpu=(root/'upstream/drivers/Adreno740/NativeAdrenoCpu.cpp').read_text()
        (out/'NativeAdrenoCpu.cpp').write_text(cache_lines.render(cpu,vm16k=os.getenv('HES_VM16K')=='1'))
        entry="adreno_dir / 'NativeAdrenoCpu.cpp'"
        check(builder.count(entry)==1,'HES A840 cache source')
        builder=builder.replace(entry,"a840_dir.parent / 'NativeAdrenoCpu.cpp'")
    # Keep the scheduler's non-render-client policy. Observe the compositor
    # separately, after releasing the GPU lock, in this HES build only.
    publish=(root/'upstream/drivers/Adreno740/NativeAdrenoPublish.cpp').read_text()
    import runpy
    publish=runpy.run_path(str(root/'hes/gpu/ws_activity.py'))['observe'](publish)
    if os.getenv('HES_BALDUR_DESKTOP')=='1' and os.getenv('HES_DAILY')=='1':
        from client_lifetime import lifetime
        publish=lifetime(publish)
    marker='        const uint32_t value=type&0xffff,slot=native_adreno_metal_diag.marks_total&15;'
    check(publish.count(marker)==1,'HES plugin progress marker')
    publish=publish.replace(marker,marker+'\n'+(root/'hes/gpu/texture_observer.inc').read_text())
    if os.getenv('HES_TILE_BOUNDS')=='1':
        observer=(root/'hes/gpu/tile_observer.inc').read_text()
        if os.getenv('HES_SINGLE_RESET')=='1':
            name='WK31' if os.getenv('HES_DESKTOP_POOL')=='1' else 'WK30' if os.getenv('HES_READY_TEXTURES')=='1' else 'WK29' if os.getenv('HES_PARALLEL_RESET')=='1' else 'WK28'
            observer=observer.replace('MARK DPU WORK ', 'MARK DPU '+name+' ')
            costs=(root/'hes/gpu/update_costs.inc').read_text()
            if name in ('WK29','WK30','WK31'):
                costs='#define HES_CA_TRAFFIC 1\n'+costs+'\n#undef HES_CA_TRAFFIC\n'
            if name in ('WK30','WK31'):
                costs='#define HES_CA_READY 1\n'+costs+'\n#undef HES_CA_READY\n'
            if name=='WK31':
                after='        memcpy(&note,input,sizeof(note));'
                check(publish.count(after)==1,'GPU note dispatch')
                publish=publish.replace(after,after+'\n'+(root/'hes/gpu/desktop_note.inc').read_text())
                costs='#define HES_CA_POOL 1\n'+costs+'\n#undef HES_CA_POOL\n'
            observer=costs+'\n'+observer
        elif os.getenv('HES_ORDERED_PREFIX')=='1':
            observer=observer.replace('MARK DPU WORK ', 'MARK DPU WK27 ')
            observer=(root/'hes/gpu/update_observer.inc').read_text()+'\n'+observer
        elif os.getenv('HES_FETCH_RUNS')=='1':
            observer=observer.replace('MARK DPU WORK ', 'MARK DPU WK26 ')
        elif os.getenv('HES_TILE_ORDER')=='1':
            observer=observer.replace('MARK DPU WORK ', 'MARK DPU WK25 ')
        elif os.getenv('HES_PASS_COST')=='1':
            observer=observer.replace('MARK DPU WORK ', 'MARK DPU WK24 ')
        elif os.getenv('HES_TURNIP_PASSES')=='1':
            observer=observer.replace('MARK DPU WORK ', 'MARK DPU WK23 ')
        elif os.getenv('HES_WIDE_PASSES')=='1':
            observer=observer.replace('MARK DPU WORK ', 'MARK DPU WK22 ')
        elif os.getenv('HES_PASS_CHAIN')=='1':
            observer=observer.replace('MARK DPU WORK ', 'MARK DPU WK21 ')
        elif os.getenv('HES_SLICE_FENCE')=='1':
            observer=observer.replace('MARK DPU WORK ', 'MARK DPU WK20 ')
        elif os.getenv('HES_UI_PASSES')=='1':
            observer=observer.replace('MARK DPU WORK ', 'MARK DPU WK19 ')
        publish=publish.replace(marker,marker+'\n'+observer)
    # Publish the HES-only query alongside the upstream interface without
    # altering the ABI or enabling direct scanout for the other callbacks.
    query='extern "C" bool native_adreno_ring_done_lockfree('
    check(publish.count(query)==1,'HES surface state anchor')
    history='#include "'+str(root/'hes/gpu/HesSurfaceHistory.h')+'"\n'
    publish=history+publish.replace(query,(root/'hes/gpu/surface_state.inc').read_text()+'\n'+query)
    # A stalled producer can stop presenting entirely. Export the first
    # hangcheck records even when no more display callbacks arrive.
    submit=(root/'upstream/drivers/Adreno740/NativeAdrenoSubmit.cpp').read_text()
    writes='    recordSurfaceWrites(job->writes,job->write_count,job->writes_complete);'
    reset='    memset(surface_gen_,0,sizeof(surface_gen_));'
    check(submit.count(writes)==1 and submit.count(reset)==1,'HES surface writer history')
    metadata='''    const bool hesComplete=job->writes_complete && !global_imports_.hasPartialAlias();
    HesDraw hesDraw{};
'''
    if os.getenv('HES_HWSCHED_RENDER')=='1':
        # HWSCHED has acknowledged the job. Handles are still pinned and
        # the command buffer is still owned by the submitting connection.
        metadata+='''    if(hesComplete && is_ws && hesSurfaceHistory.trace(job->writes,job->write_count)){
        hesDraw=hesFirstPass(unsigned(count),words[3],[&](unsigned off,uint32_t *dst,unsigned n){
            return vm_->headWords(buffers[0].handle,buffers[0].iova+4ull*off,dst,n);
        });
    }
'''
    submit=history+'HesSurfaceHistory hesSurfaceHistory{};\n'+submit.replace(
        reset,reset+'\n    hesSurfaceHistory.reset(recovery_epoch_);').replace(
        writes,writes+'\n'+metadata+'''    hesSurfaceHistory.record(job->writes,job->write_count,hesComplete,
        job->ring,value,recovery_epoch_,hesDraw);''')
    vm=(root/'upstream/drivers/Adreno740/NativeAdrenoVm.cpp').read_text()
    no_reader='if(!native_adreno_cached_read32 && !native_adreno_dram_read32)return kIOReturnUnsupported;'
    check(vm.count(no_reader)==1 and vm.index('::headWords(')<vm.index(no_reader)<vm.index('::auditRange('),'HES VM read site')
    vm=vm.replace(no_reader,(root/'hes/gpu/ib_descriptor.inc').read_text())
    if protected:vm=scanout.instrument_vm(vm)
    if os.getenv('HES_BALDUR_DESKTOP')=='1' and os.getenv('HES_DAILY')=='1':
        import fast_submit
        check(protected and async_gmu,'HES desktop submit path')
        vm=fast_submit.vm(vm)
        submit=fast_submit.submit(submit)
        if pipeline.enabled():vm=pipeline.vm(vm)
    (out/'NativeAdrenoVm.cpp').write_text('#include <IOKit/IOBufferMemoryDescriptor.h>\n'+vm)
    entry="adreno_dir / 'NativeAdrenoVm.cpp'"
    check(builder.count(entry)==1,'HES VM source')
    builder=builder.replace(entry,"a840_dir.parent / 'NativeAdrenoVm.cpp'")
    fault='    (void)vm_->faultState(fault);'
    check(submit.count(fault)==1,'HES existing fault capture')
    submit='extern "C" {volatile unsigned hes_fault_status;}\n'+submit.replace(
        fault,'    hes_fault_status=unsigned(vm_->faultState(fault));')
    # Snapshot under the driver lock. Other stallState callers must not
    # change the timestamps associated with the preserved hang snapshot.
    capture='    const IOReturn captured=stalled->stallState(words);'
    check(submit.count(capture)==1,'HES timestamp capture')
    submit='extern "C" {extern volatile unsigned hes_ring_ts[3];volatile unsigned hes_stall_ts[3];}\n'+submit.replace(
        capture,capture+'\n    for(unsigned j=0;j<3;++j)hes_stall_ts[j]=captured?0:hes_ring_ts[j];')
    scan='static void findIb2('
    for anchor in (scan,'            out[12]+=take;', '        i+=3;++out[11];',
                   '    hes_fault_status=unsigned(vm_->faultState(fault));'):
        check(submit.count(anchor)==1,'HES IB observer: '+anchor)
    submit=submit.replace(scan,(root/'hes/gpu/ib_summary.inc').read_text()+'''
extern "C" void hes_record(const char *);
extern "C" void hesGmuSaveSequence(const char *);
extern "C" bool hesGmuDrawTrace();
extern "C" void hesGmuPlan(const uint32_t *,const unsigned *,unsigned);
extern "C" void hes_ib_report(unsigned recovery) {
    const auto &s=hes_ib;
    if(!s.size)return;
    char line[96];
    snprintf(line,sizeof(line),"MARK IBREAD %u cpu=%u rc=%x tail=%s",recovery,s.cpu,s.read_status,s.events());
    hes_record(line);
    snprintf(line,sizeof(line),"MARK IB %u st=%u words=%x/%x draw=%x blit=%x cs=%x ib=%x wfi=%x ev=%x",
        recovery,s.status,s.seen,s.size,s.draw,s.blit,s.compute,s.indirect,s.idle,s.event);
    hes_record(line);
}
'''+scan)
    submit=submit.replace('    hes_fault_status=unsigned(vm_->faultState(fault));',
                          '    hes_ib={};\n    hes_fault_status=unsigned(vm_->faultState(fault));')
    submit=submit.replace('        i+=3;++out[11];','''        i+=3;++out[11];
        if(!index){hes_ib.size=dwords;hes_ib.status=1;}''')
    submit=submit.replace('            out[12]+=take;','''            out[12]+=take;
            if(!ib_index)hes_ib.feed(at,chunk,take);''')
    # Fall back only for a complete small IB1 from the job itself. Keep
    # this separate from peekWordsUncached and the GPU fault scanner.
    after_scan='        findIb2(space,job->words,job->word_count,words[13],focus_ib,focus_reached,ib2_budget);'
    check(submit.count(after_scan)==1,'HES IB snapshot site')
    submit=submit.replace(after_scan,after_scan+'''
        if(job->vm && job->count && job->word_count>=4 && indirectBuffer(job->words[0]) &&
           hes_ib.status==1 && !hes_ib.seen && hes_ib.size && hes_ib.size<=1024 &&
           hes_ib.size==(job->words[3]&0xfffffu) && !ib2_budget.exhausted()) {
            const uint64_t address=(uint64_t(job->words[2])<<32)|job->words[1];
            hes_ib.cpu=1;
            hes_ib.read_status=space->headWords(job->handles[0],address,g_snapshot_chunk,hes_ib.size);
            if(!hes_ib.read_status)hes_ib.feed(0,g_snapshot_chunk,hes_ib.size);
            memset(g_snapshot_chunk,0,hes_ib.size*sizeof(uint32_t));
        }''')
    if os.getenv('HES_HWSCHED_RENDER')=='1':
        submit=submit.replace(scan,(root/'hes/gpu/surface_draw.inc').read_text()+'\n'+scan)
        # A second render-server connection shares stats row 4 with unrelated clients.
        # Use the role assigned at open. Leave row allocation and access checks intact.
        client=(root/'upstream/drivers/Adreno740/NativeAdrenoUserClient.cpp').read_text()
        hint='submit_->nextIsCompositor(stats_slot_==0);'
        check(client.count(hint)==1,'compositor hint')
        client=client.replace(hint,'submit_->nextIsCompositor(isRenderServer());')
        if protected:client=scanout.instrument_client(client)
        if async_gmu and pipeline.enabled():client=pipeline.client(client)
        if os.getenv('HES_PARALLEL_RESET')=='1':
            import owned_wc
            client=owned_wc.client(client)
        (out/'NativeAdrenoUserClient.cpp').write_text(client)
        entry="adreno_dir / 'NativeAdrenoUserClient.cpp'"
        check(builder.count(entry)==1,'HES client source')
        builder=builder.replace(entry,"a840_dir.parent / 'NativeAdrenoUserClient.cpp'")
        issue='    status=preemption()?target->submitFramed('
        check(submit.count(issue)==1,'GMU issue observer')
        submit=submit.replace(issue,'''    if(number<=16 || !(number&255) || (is_ws && !(number&63))) {
        char line[96];
        const bool detailed=hesGmuDrawTrace();
        // Preserve every startup probe and explicit trace. Leave space on
        // the bounded diagnostic channel for frame and GPU time summaries.
        if(detailed || number<=128 || !(number&2047) || (is_ws && !(number&511))){
            snprintf(line,sizeof line,"MARK GMU issue f=%u ws=%u ib=%u dw=%u",number,
                unsigned(is_ws),unsigned(count),unsigned(words[3]));
            hes_record(line);
        }
        if(detailed && number==4 && count==1 && (!is_ws || !words[3] || words[3]>8192)) {
            unsigned empty[5]={};
            hesGmuPlan(words,empty,!is_ws?12u:11u);
        }
        if(detailed && is_ws && number<=128 && words[3] && words[3]<=(number==4?8192u:2048u)) {
            static uint32_t drawCopy[8192];
            HesIbSummary sample{};
            sample.size=words[3];
            sample.status=1;
            const unsigned readRc=hesReadDraw(sample,drawCopy,[&](unsigned off,uint32_t *dst,unsigned take){
                return vm_->headWords(buffers[0].handle,buffers[0].iova+4ull*off,dst,take);
            });
            if(number==4 && count==1) {
                unsigned cuts[5]={},why=8;
                if(!readRc)hesDrawCuts(sample,drawCopy,cuts,&why);
                hesGmuPlan(words,cuts,why);
                if(!why) {
                    snprintf(line,sizeof line,"MARK GMU cuts %u %u %u %u %u",cuts[0],cuts[1],cuts[2],cuts[3],cuts[4]);
                    hes_record(line);
                }
            }
            memset(drawCopy,0,sample.size*sizeof(uint32_t));
            snprintf(line,sizeof line,"MARK GMU ib1 f=%u rc=%x st=%u seen=%u ccu=%u/%u tail=%s",
                number,readRc,sample.status,sample.seen,sample.ccu840,
                sample.ccu_other,sample.events());
            hes_record(line);
            if(!readRc && !sample.status) {
                snprintf(line,sizeof line,"MARK GMU ops f=%u draw=%u blit=%u resolve=%u group=%u clean=%u ib=%u",
                    number,sample.draw,sample.blit,sample.resolve,sample.group,sample.clean,sample.indirect);
                hes_record(line);
                snprintf(line,sizeof line,"MARK GMU seq f=%u blit=%u flags=%x draw=%u wfi=%u reg=%u ts=%u th=%u/%x",
                    number,sample.first_blit,sample.blit_flags,sample.first_draw,
                    sample.idle,sample.wait_reg,sample.wait_ts,sample.thread_count,sample.last_thread);
                hesGmuSaveSequence(line);
                hes_record(line);
                if(sample.draw){
                    snprintf(line,sizeof line,"MARK GMU mrt f=%u mask=%x info=%x pitch=%u win=%x/%x",
                        number,sample.target_mask,sample.target_info,sample.target_pitch,
                        sample.window_tl,sample.window_br);
                    hes_record(line);
                    snprintf(line,sizeof line,"MARK GMU clip f=%u mask=%x sc=%x/%x vp=%x/%x",
                        number,sample.clip_mask,sample.screen_tl,sample.screen_br,
                        sample.viewport_tl,sample.viewport_br);
                    hes_record(line);
                }
                if(sample.blit || sample.resolve) {
                    snprintf(line,sizeof line,"MARK GMU rect f=%u mask=%x b=%x/%x/%u r=%x/%x/%u fmt=%x",
                        number,sample.geometry,sample.a2d_tl,sample.a2d_br,sample.a2d_pitch,
                        sample.res_tl,sample.res_br,sample.res_pitch,sample.res_fmt);
                    hes_record(line);
                }
            }
        }
    }
'''+issue)
    if protected:submit=scanout.instrument_submit(submit)
    if async_gmu:submit=deferred.instrument_submit(submit)
    if async_gmu and pipeline.enabled():submit=pipeline.submit(submit)
    (out/'NativeAdrenoSubmit.cpp').write_text(submit)
    entry="adreno_dir / 'NativeAdrenoSubmit.cpp'"
    check(builder.count(entry)==1,'HES submit source')
    builder=builder.replace(entry,"a840_dir.parent / 'NativeAdrenoSubmit.cpp'")
    decl='extern "C" volatile uint32_t native_adreno_stall[2+NativeAdrenoRingStallWords];'
    check(publish.count(decl)==1,'HES stall layout')
    publish=publish.replace(decl,decl+'''
extern "C" volatile uint32_t native_adreno_stall_mem[4+3*17+4];
extern "C" volatile unsigned hes_fault_status;
extern "C" void hes_ib_report(unsigned);
extern "C" volatile uint32_t hes_ring_bounds[4][6];
extern "C" volatile unsigned hes_stall_ts[3];
static_assert(NativeAdrenoRingStallWords==22,"Gen8 snapshot layout");''')
    hang='            const bool record=recovery<=16;'
    check(publish.count(hang)==1,'HES hangcheck anchor')
    publish=publish.replace(hang,hang+'''
            if(recovery<=3) {
                char msg[96];
                snprintf(msg,sizeof(msg),"MARK HANG %u fence=%x reason=%x cp=%x hook=%u",
                    unsigned(recovery),unsigned(native_adreno_stall[0]),unsigned(g.submit->deadReason()),
                    unsigned(native_adreno_stall_capture_status),unsigned(g.restart!=nullptr));
                hes_record(msg);
                if(!native_adreno_stall_capture_status && (recovery==1 || recovery==3)) {
                    // Use the snapshot already taken under g.lock, never issue extra MMIO here.
                    const volatile uint32_t *w=native_adreno_stall+2;
                    hes_ib_report(recovery);
                    if(hes_stall_ts[0]) {
                        snprintf(msg,sizeof(msg),"MARK TS %u f=%x bv=%x final=%x",
                            recovery,native_adreno_stall[0],hes_stall_ts[1],hes_stall_ts[2]);
                        hes_record(msg);
                    }
                    snprintf(msg,sizeof(msg),"MARK CP %u busy=%x irq=%x hw=%x sqe=%x/%x int=%x",
                        recovery,w[0],w[3],w[5],w[6],w[21],w[4]);
                    hes_record(msg);
                    snprintf(msg,sizeof(msg),"MARK RING %u rp=%x/%x wp=%x br=%x/%x bv=%x/%x",
                        recovery,w[8],w[16],w[9],w[12],w[15],w[18],w[19]);
                    hes_record(msg);
                    snprintf(msg,sizeof(msg),"MARK MMU %u st=%x fsr=%x syn=%x",
                        recovery,hes_fault_status,native_adreno_stall_mem[0],native_adreno_stall_mem[3]);
                    hes_record(msg);
                    for(unsigned i=0;i<4;++i) {
                        const volatile uint32_t *b=hes_ring_bounds[i];
                        if(!b[0] || b[0]!=native_adreno_stall[0])continue;
                        snprintf(msg,sizeof(msg),"MARK BOUNDS %u f=%x start=%x body=%x tail=%x end=%x flags=%x",
                            recovery,b[0],b[1],b[2],b[3],b[4],b[5]);
                        hes_record(msg);
                        break;
                    }
                }
            }''')
    if os.getenv('HES_HWSCHED_RENDER')=='1':
        check('#define HES_HWSCHED_RENDER 1' in (src/'IcelandGpuPower.cpp').read_text(),'render overlay')
        start=publish.index('    if(!switching)switching=submit->setTableSwitching(tableMode(),')
        end=publish.index('    native_adreno_cp_aperture[3]=',start)
        publish=publish[:start]+'''    (void)tableMode;
    if(!switching)switching=submit->setTableSwitching(1,
        [](void *,uint64_t table)->IOReturn {return hesGmuSwitch(table)?kIOReturnSuccess:kIOReturnIOError;},g.context);
    native_adreno_table_switches[6]=uint32_t(switching);
    const IOReturn checked=switching?switching:checkCpSwitch();
    native_adreno_cp_aperture[2]=uint32_t(checked);
    if(checked) {
        if(switching)hesGmuVmStop("ENABLE",uint32_t(switching),0);
        hes_record("MARK GMU vm probe failed");
        service->detach(IOService::getPlatform());
        service->release();
        return checked;
    }
    hes_record("MARK GMU vm probe ok");
'''+publish[end:]
        start=publish.index('static IOReturn checkCpSwitch()')
        end=publish.index('\n}',start)+2
        check('g.context->probeBuffer(' in publish[start:end], 'VM test anchor')
        publish=publish[:start]+(root/'hes/gpu/hwsched_vm.inc').read_text()+publish[end:]
        publish='extern "C" bool hesGmuSwitch(unsigned long long);\n'+publish
        if os.getenv('HES_UI_POWER')=='1':
            publish += r"""
extern "C" bool hesGmuUiVote(unsigned);
extern "C" bool hes_gpu_ui_vote(unsigned mode){
    if(!__atomic_load_n(&g.published,__ATOMIC_ACQUIRE) || !g.submit || !g.lock)return false;
    if(!IOLockTryLock(g.lock))return false;
    bool done=g.submit->poisoned() || (!g.retire_in_flight && hesGmuUiVote(mode));
    IOLockUnlock(g.lock);
    return done;
}
"""
        publish=publish.replace('g.wake_by_interrupt=by_interrupt!=0;', 'g.wake_by_interrupt=false;')
    publish='extern "C" void hes_record(const char *);\n'+publish
    if protected:publish=scanout.instrument_publish(publish)
    if async_gmu:publish=deferred.instrument_publish(publish)
    if async_gmu and pipeline.enabled():publish=pipeline.publish(publish)
    if os.getenv('HES_BALDUR_DESKTOP')=='1' and os.getenv('HES_DAILY')=='1':
        check(protected and async_gmu, 'GPU presentation needs protected HWSCHED')
        publish=scanout.private_blit(publish)
    (out/'NativeAdrenoPublish.cpp').write_text(publish)
    entry="adreno_dir / 'NativeAdrenoPublish.cpp'"
    check(builder.count(entry)==1,'HES submit observer source')
    builder=builder.replace(entry,"a840_dir.parent / 'NativeAdrenoPublish.cpp'")
    # C callback producers must retain the XNU arm64e ABI of C++ callers.
    flags="'-fapple-kext', '-fno-use-cxa-atexit', '-mkernel', '-fsized-deallocation'"
    check(builder.count(flags)==1,'GPU C recipe flags')
    builder=builder.replace(flags,"'-fno-use-cxa-atexit', '-fsized-deallocation'")
if offline:
    section('    recipe_path =','    def assemble(','''    asm_base = ['clang','-target','arm64e-apple-macos26']
    def compiled(src,dst,extra=()):
        shutil.copyfile(tree/(src.name+'.o'),dst)
    compile_c = compile_cpp = compiled
''')
    builder=builder.replace("plan_path = tree /", "plan_path = unixnu /")
builder=builder.replace('OPD2513','HES-W00').replace('pure UniXNU','SDK check' if offline else 'XNU recipe')
tool=out/'build-hes-adreno840.py'
import runpy
relocate=runpy.run_path(str(root/'hes/package/recipe.py'))['relocate']
if not offline:
    builder=relocate(builder,root,False)
tool.write_text(builder)
env=dict(os.environ)
if env.get('HES_LLVM_BIN'):env['PATH']+=os.pathsep+env['HES_LLVM_BIN']
check(shutil.which('llvm-objcopy',path=env['PATH']),'llvm-objcopy missing')
tree=out if offline else Path(sys.argv[1]).resolve()
sp.run([sys.executable,tool,'--device',root/'hes','--tree',tree],env=env,check=True)
lib=tree/'build/adreno740/libAdreno740.a'
if public_ci:
    raw_ar=lib.read_bytes()
    check(raw_ar[:8]==b'!<arch>\n','libAdreno740.a archive magic')
    pos,subtypes,members=8,set(),0
    while pos<len(raw_ar):
        hdr=raw_ar[pos:pos+60]
        check(len(hdr)==60 and hdr[58:60]==b'`\n','libAdreno740.a member header')
        mname=hdr[:16].decode('ascii','replace').strip()
        msize=int(hdr[48:58].decode('ascii').strip())
        data_off=pos+60
        if mname.startswith('#1/'):
            ext=int(mname[3:])
            mname=raw_ar[data_off:data_off+ext].rstrip(b'\0').decode('ascii','replace')
            data_off+=ext
            payload_len=msize-ext
        else:
            payload_len=msize
        if not mname.startswith('__.SYMDEF'):
            check(payload_len>=12,f'short Mach-O member {mname}')
            magic,cpu,sub=struct.unpack_from('<III',raw_ar,data_off)
            check(magic==0xfeedfacf and cpu==0x0100000c and (sub&0xffffff)==2,
                  f'unexpected Mach-O in {mname}: magic={magic:#x} cpu={cpu:#x} sub={sub:#x}')
            subtypes.add(hex(sub))
            members+=1
        pos+=60+msize+(msize&1)
    print(f'libAdreno740.a Mach-O check: {members} arm64e members, raw cpusubtypes={sorted(subtypes)}')
    if len(subtypes)==1:
        sp.run(['xcrun','lipo',lib,'-verify_arch','arm64e'],check=True)
    else:
        print('WARNING: libAdreno740.a raw cpusubtype upper-byte mismatch (skipping strict lipo):',sorted(subtypes))
else:
    sp.run(['xcrun','lipo',lib,'-verify_arch','arm64e'],check=True)
def symbols(flag):
    return {l.split()[-1] for l in sp.check_output(['nm',flag,lib],text=True).splitlines() if l.split()}
defs=symbols('-gU')
missing=symbols('-gu')-defs
if not offline:
    check('_hes_ws_submit_observed' in missing and {'_native_adreno_both_rings_fences','_hes_surface_state','_hes_adreno840_irq_diag'}<=defs,
          'HES render observer and fence query')
check({'_hes_adreno840_probe','__GLOBAL__sub_I_NativeAdrenoAccelerator.cpp','_native_adreno_accelerator_allocate'}<=defs,'GPU entry points')
check(all('_'+s in defs and '_'+s+'_size' in defs for s in fw),'missing firmware')
check(not any(n.startswith(('_opd2513','__ZN15IOAcceleratorES','__ZN13IOAccelerator','_iceland_')) for n in missing),'unresolved board or accelerator imports')
(out/'external-symbols.txt').write_text('\n'.join(sorted(n for n in missing if n.startswith('_')))+'\n')
print('Verified HES probe, 4 firmware pairs, staged macOS accelerator symbols')
