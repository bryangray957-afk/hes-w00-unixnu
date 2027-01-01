"""Optional HES CPU presenter. Applied to the generated private source only."""
import os
from pathlib import Path


def one(text, anchor, replacement):
    if text.count(anchor) != 1:
        raise ValueError('HES presenter anchor ' + repr(anchor))
    return text.replace(anchor, replacement)


def grouped_rows(text):
    # Retain the original timing, conversion table, length and writer checks.
    start = text.index('static bool convertHalfRows(')
    end = text.index('\n}', start) + 2
    rows = text[start:end]
    rows = one(rows, 'unsigned timingId=0)', 'unsigned timingId=0,bool cachedSlot=false)')
    rows = one(rows, '    const uint64_t begin=timingId?', '''    const bool grouped=cachedSlot && width==1440 && height==2304 &&
        dstStride==5760 && srcStride==11520 &&
        !((reinterpret_cast<uintptr_t>(src)|reinterpret_cast<uintptr_t>(dst))&7);
    const uint64_t begin=timingId?''')
    loop = '        for(uint32_t x=0;x<width;++x) {'
    rows = one(rows, loop, '''        if(grouped){
            hesPackedRow(in,const_cast<uint32_t *>(out),table);
            continue;
        }
''' + loop)
    return text[:start] + Path(__file__).with_name('HesFastRows.h').read_text() + rows + text[end:]


def grouped_sync(text):
    """Only batch the exact full-size FP16 map already checked by the presenter."""
    start = text.index('        const bool fullLinear=primary && nativeFull')
    end = text.index(';', start) + 1
    linear = text[start:end]
    text = one(text, linear + '\n', '')
    flush = '        flush_dcache64((addr64_t)source->getVirtualAddress(),(unsigned)source->getLength(),false);'
    text = one(text, flush, linear + '''
        const bool regionSync=fullLinear && half && sourceStride==11520 &&
            length==1440ull*2304*4 && allocation==length*2 && source->getLength()==allocation &&
            hes_sync_fp16(source->getVirtualAddress(),source->getLength());
        if(!regionSync){
    ''' + flush + '''
        }''')
    text = one(text, '(unsigned(async)<<2);', '(unsigned(async)<<2)|(unsigned(regionSync)<<3);')
    # Only reject a provably changed source before writing the private
    # BGRA slot. The full sync and the final commit guard are unchanged.
    point = '            if(scan)hesStage.invalidate();'
    text = one(text, point, '''            if(scan && regionSync && !hesStable(true))return;
''' + point)
    # Keep the full timing source byte-for-byte present for the package audit.
    anchor = Path(__file__).with_name('HesFrameCost.h').read_text()
    return one(text, anchor, 'extern "C" int hes_sync_fp16(uintptr_t,size_t);\n' + anchor)


def frame_flow_header(env):
    """NativeLegacyDisplay and the frequency governor build separately."""
    header = Path(__file__).with_name('HesFrameFlow.h').read_text()
    if env.get('HES_BALDUR_DESKTOP') == '1' and env.get('HES_DAILY') == '1':
        header = '#define HES_GPU_FAST_SUBMIT 1\n' + header
        if env.get('HES_ASYNC_GMU') == '1':
            if env.get('HES_GMU_YIELD') != '1':
                header = '#define HES_HFI_TIMING 1\n' + header
            if env.get('HES_BALDUR_DVFS') != '1':
                header = '#define HES_RETIRE_VOTES 1\n' + header
                if env.get('HES_GUARDED_SCANOUT') == '1' and env.get('HES_GMU_YIELD') != '1':
                    header = '#define HES_ASYNC_CLIENT 1\n' + header
    if env.get('HES_ASYNC_GMU') == '1':
        header = '#define HES_ASYNC_GMU 1\n' + header
    if env.get('HES_FRAME_VOTE') == '1':
        header = '#define HES_FRAME_VOTE 1\n' + header
        if env.get('HES_WIDE_PASSES') == '1' and env.get('HES_TABLET_UI') == '1':
            header = '#define HES_TAP_FLOW 1\n' + header
            if env.get('HES_UI_MEMLAT')=='1':
                header = '#define HES_CLICK_TIMING 1\n' + header
                if env.get('HES_ORDERED_PREFIX')=='1':
                    header = '#define HES_CLICK_DETAIL 1\n' + header
                    if env.get('HES_ROOT_STAGE')=='1' and env.get('HES_DAILY')=='1':
                        header = '#define HES_CLICK_WAITS 1\n' + header
    if env.get('HES_MOTION_GPU') == '1':
        header = '#define HES_WS_TIMING 1\n' + header
    return header


def frame_flow(text):
    """Only span consecutive successful asynchronous full-panel transactions."""
    anchor = Path(__file__).with_name('HesFrameCost.h').read_text()
    header = frame_flow_header(os.environ)
    text = one(text, anchor, anchor + '\n#define HES_FRAME_FLOW 1\n' + header)
    anchor = '                    recordWork(true);'
    text = one(text, anchor, '''                    if(regionSync){
                        hesFlow.offer(traceId(request),validatedMachAt(request),cost.t[0],
                                      mach_absolute_time(),hesRead.stamp.id,vsyncHz);
                    }else hesFlow.reset();
''' + anchor)
    anchor = '    void finishTransfer(const OriginalLegacySwapRequest *request,bool force=false,uint64_t confirmedTime=0) {'
    text = one(text, anchor, anchor + '''
        if(primary && (!confirmedTime || hesFlow.last!=confirmedTime))hesFlow.reset();''')
    # Blank requests can be retired without the timer. Don't count them as a missed frame.
    return text


def validated_slots(text):
    # Baldur's no-head fix. Capacity failure precedes all blanking and
    # console handoff side effects. The original gated cleanup owns reset.
    header=Path(__file__).with_name('HesValidated.h').resolve()
    a=text.index('    const OriginalLegacySwapRequest *validated[8]={};')
    b=text.index('    void note(unsigned event,int slot,',a)
    text=f'#include "{header}"\n'+text[:a]+'''    HesValidated<OriginalLegacySwapRequest> hesValidated;
    bool isValidated(const OriginalLegacySwapRequest *r) const {return hesValidated.find(r).id!=0;}
    void removeValidated(const OriginalLegacySwapRequest *r) {hesValidated.remove(r);}
    uint64_t traceId(const OriginalLegacySwapRequest *r) const {return hesValidated.find(r).id;}
    uint64_t validatedMachAt(const OriginalLegacySwapRequest *r) const {return hesValidated.find(r).at;}
    static uint64_t hesUs(uint64_t mt){uint64_t ns=0;absolutetime_to_nanoseconds(mt,&ns);return ns/1000;}
    static uint64_t nowUs(){return hesUs(mach_absolute_time());}
    unsigned validatedCount() const {return hesValidated.count();}
    void stat(unsigned i){__atomic_fetch_add(&native_legacy_swapstat[i],1u,__ATOMIC_RELAXED);}
'''+text[b:]
    a=text.index('    uint64_t sinceValidated(')
    b=text.index('\n    }',a)
    text=text[:text.index('{',a)+1]+'''
        const auto at=validatedMachAt(request);
        return at?nowUs()-hesUs(at):0;'''+text[b:]
    a=text.index('    void addValidated(')
    b=text.index('\n    }',a)+6
    text=text[:a]+text[b:]
    reset='for(unsigned i=0;i<8;++i){validated[i]=nullptr;validatedAt[i]=0;validatedAtMach[i]=0;traceRequestIds[i]=0;}'
    if text.count(reset)!=2:raise ValueError('HES queue reset changed')
    text=text.replace(reset,'hesValidated.reset();')
    for spaces in (16,24):
        text=one(text,'for(unsigned i=0;i<8;++i)\n'+' '*spaces+
                 'if(validated[i]==request){obsValidatedUs=validatedAt[i];break;}',
                 'obsValidatedUs=hesUs(validatedMachAt(request));')
    marker='        if(accepted){\n#if defined(NATIVE_LEGACY_MACOS)'
    text=one(text,marker,'''        if(accepted && !hesValidated.add(request,mach_absolute_time())){
            native_legacy_swap_validation_observed(false,6,request,surface);
            return false;
        }
'''+marker)
    text=one(text,'addValidated(request);stat(0);note(1,-1,request);','stat(0);note(1,-1,request);')
    if any(s in text for s in ('validated[','traceRequestIds[','validatedAt[')):
        raise ValueError('obsolete HES validation lookup')
    return text


def gpu_present(text):
    """The daily hes-dpu=3 contract never hands a real surface to the CPU."""
    text = validated_slots(text)
    # First-four-surface diagnostics prepare and walk a descriptor solely
    # to report physical segment counts. Only the DPU may pin a scanout.
    a=text.index('static void noteSurface(OSObject *surface,IOMemoryDescriptor *memory)')
    b=text.index('\n}',a)+2
    if 'memory->getPhysicalSegment(' not in text[a:b] or text.count('noteSurface(surface,memory);')!=2:
        raise ValueError('HES legacy surface diagnostic changed')
    text=(text[:a]+text[b:]).replace('        noteSurface(surface,memory);\n','')
    # Capture the sequence and timestamp before handing off the frame.
    # A completion still looks up the live sequence after the asynchronous wait.
    text=one(text,'        if((hesBgraDirect || hesHalfDirect) && hesFlipTimer && hesLeaseTimer &&',
             '''        const auto hesHead=hesValidated.find(request);
        if((hesBgraDirect || hesHalfDirect) && hesFlipTimer && hesLeaseTimer &&''')
    text=one(text,'!hesSubmission.request && isValidated(request) && request==pendingSwapRequest()){',
             '!hesSubmission.request && hesHead.id && request==pendingSwapRequest()){')
    text=one(text,'hesFlow.offer(traceId(request),validatedMachAt(request),cost.t[0],programmed,sourceId,vsyncHz);',
             'hesFlow.offer(hesHead.id,hesHead.at,cost.t[0],programmed,sourceId,vsyncHz);')
    text=one(text,'hesSubmission={request,nullptr,traceId(request),length,0,programmed,0,0,0,false};',
             'hesSubmission={request,nullptr,hesHead.id,length,0,programmed,0,0,0,false,false,half};')
    text=one(text,'if(!isValidated(request) || request!=pendingSwapRequest() || traceId(request)!=job.seq){',
             'if(!job.seq || request!=pendingSwapRequest() || traceId(request)!=job.seq){')
    text = one(text, '#define HES_GUARDED_SCANOUT 1', '''#define HES_GUARDED_SCANOUT 1
#define HES_GPU_PRESENT 1
extern "C" bool hes_dpu_gpu_copy(IOMemoryDescriptor *,bool,bool,bool *retry=nullptr);
extern "C" void hes_dpu_gpu_latched();''')
    if os.getenv('HES_WS_FENCE')=='1':
        text=one(text,'#define HES_GPU_PRESENT 1','''#define HES_GPU_PRESENT 1
#define HES_WS_FENCE 1
extern "C" uint64_t hes_scanout_progress();
extern "C" bool hes_scanout_watch(void *,uint64_t);
extern "C" bool hes_scanout_unwatch(void *,bool);''')
        text=one(text,'        const auto hesHead=hesValidated.find(request);','''        const auto hesHead=hesValidated.find(request);
        // Same gated kick as hesRetryProducer. This token only requests
        // another check. Neither the DMA guard nor the latch uses it.
        hesBeforeClaim=hes_scanout_progress();''')
    # As in Baldur's GOP fence switch, parse immutable options just once.
    # A single atomic word also works when validation and retirement race
    # on the first frame. No dynamic C++ static initialization in XNU.
    for arg, flag in (('validate','Validate'),('transfer','Transfer')):
        text = one(text, f'unsigned enabled=0;PE_parse_boot_argn("offline-legacy-{arg}",&enabled,sizeof(enabled));',
                   f'const bool enabled=hesSwapOptions() & Hes{flag};')
    text = one(text, '''unsigned retire=0,cpuPresent=0;
        PE_parse_boot_argn("offline-legacy-retire",&retire,sizeof(retire));
        PE_parse_boot_argn("offline-legacy-cpu-present",&cpuPresent,sizeof(cpuPresent));
        return retire==1 || cpuPresent==1;''', 'return hesSwapOptions() & HesRetire;')
    text = one(text, '    void kickOnce() {', '''    unsigned hesEvictAttempts=0;
    enum : unsigned { HesValid=1,HesGpu=2,HesValidate=4,HesTransfer=8,HesRetire=16 };
    static unsigned hesSwapOptions(){
        static unsigned cached=0;
        const unsigned flags=__atomic_load_n(&cached,__ATOMIC_RELAXED);
        if(flags)return flags;
        // Explicit mode 2 remains the legacy boot option. A GPU or DPU
        // failure at runtime must never switch mode 3 to software copying.
        unsigned mode=0,validate=0,transfer=0,retire=0,cpuPresent=0;
        const bool gpu=!PE_parse_boot_argn("hes-dpu",&mode,sizeof mode) || mode!=2;
        PE_parse_boot_argn("offline-legacy-validate",&validate,sizeof validate);
        PE_parse_boot_argn("offline-legacy-transfer",&transfer,sizeof transfer);
        PE_parse_boot_argn("offline-legacy-retire",&retire,sizeof retire);
        if(!PE_parse_boot_argn("hret",&cpuPresent,sizeof cpuPresent))
            PE_parse_boot_argn("offline-legacy-cpu-present",&cpuPresent,sizeof cpuPresent);
        const unsigned value=HesValid | (gpu?HesGpu:0u) | (validate==1?HesValidate:0u) |
            (transfer==1?HesTransfer:0u) | ((retire==1 || cpuPresent==1)?HesRetire:0u);
        __atomic_store_n(&cached,value,__ATOMIC_RELAXED);
        return value;
    }
    static bool hesGpuMode(){return hesSwapOptions() & HesGpu;}
    static bool hesGpuLayout(uint32_t w,uint32_t h,uint64_t sw,uint64_t sh,
                             const uint32_t *src,const uint32_t *dst,uint32_t bpp,
                             uint64_t stride,uint64_t size,uint64_t backing){
        return w==1440 && h==2304 && sw==w && sh==h && (bpp==4 || bpp==8) &&
            native_legacy_is_full_rect(src,w,h) && native_legacy_is_full_rect(dst,w,h) &&
            stride==uint64_t(w)*bpp && size==stride*h && backing==size;
    }
    void kickOnce() {''')
    # Keep the validator and kick in agreement. Unsupported input must be
    # refused before taking ownership, never parked at the validated head.
    anchor = '''                       native_legacy_surface_bounds_bpp(srcRect[0]+srcRect[2],srcRect[1]+srcRect[3],bpp,
                           native_legacy_surface_stride(surface),
                           native_legacy_surface_allocation(surface),memory->getLength())) {'''
    text = one(text, anchor, '''                       [&](){
                           const auto stride=native_legacy_surface_stride(surface);
                           const auto size=native_legacy_surface_allocation(surface);
                           const auto backing=memory->getLength();
                           return (!hesGpuMode() || hesGpuLayout(width,height,surfW,surfH,srcRect,dstRect,bpp,
                               stride,size,backing)) &&
                               native_legacy_surface_bounds_bpp(srcRect[0]+srcRect[2],srcRect[1]+srcRect[3],
                                                               bpp,stride,size,backing);
                       }()) {''')
    marker = '        IOMemoryMap *source=memory->map(kIOMapAnywhere|kIOMapReadOnly|kIOMapCopybackCache);'
    return one(text, marker, '''        // Direct proof was unavailable. Keep the validated head until a
        // completed GPU snapshot is latched. No map, CPU sync or pixel copy.
        if(primary && hesGpuMode()){
            if(!hesHead.id || request!=pendingSwapRequest() || hesSubmission.request ||
               traceId(request)!=hesHead.id)return;
#ifdef HES_WS_FENCE
            // A2D needs a fully retired ring. If a producer is still
            // running or just retired, give the exact direct candidate
            // one more chance before touching a private copy target.
            // Only defer after installing both a watch and a timeout.
            if((hesBgraDirect || hesHalfDirect) && hesLeaseTimer && !hesProducerWake &&
               hesProducerSignal && (hesProducerSeq!=hesHead.id || !hesProducerAttempts)){
                hesRetryProducer(request,true);
                if(hesProducerWake){
                    timedKickDeferred=true;
                    armVsync();
                    return;
                }
            }
#endif
            bool pendingProducer=false;
            if(!hesFlipTimer || video.v_rowBytes!=5760 ||
               !hesGpuLayout(width,height,surfW,surfH,srcRect,dstRect,bpp,sourceStride,
                             allocation,memory->getLength()) ||
               !hes_dpu_gpu_copy(memory,half,false,&pendingProducer)){
                timedKickDeferred=true;
                if(pendingProducer)hesRetryProducer(request);
                armVsync();
                return;
            }
            const auto programmed=mach_absolute_time();
            hesPending={};
            __atomic_store_n(hes_present_counts+5,0u,__ATOMIC_RELAXED);
            hesStage.invalidate();
            noteScanTaken(request,&scanBlank);
            shadowValid=false;
            transferred=true;
            hesFlow.offer(hesHead.id,hesHead.at,cost.t[0],programmed,0,vsyncHz);
            hesSubmission={request,nullptr,hesHead.id,length,0,programmed,0,0,0,false,true,half};
            countFormat(half?9:8);
            hesPollFlip();
            return;
        }
''' + marker)


def guarded_scanout(text):
    """Try an exact completed GPU frame before the CPU map or its maintenance."""
    anchor = 'extern "C" int hes_sync_fp16(uintptr_t,size_t);'
    text = one(text, anchor, anchor + '''
#define HES_GUARDED_SCANOUT 1
extern "C" bool hes_dpu_borrow(OSObject *,IOMemoryDescriptor *,void *,unsigned *);
extern "C" IOMemoryDescriptor *hes_dpu_evict(bool *);
extern "C" void hes_dpu_borrowed_latched();
extern "C" unsigned hes_dpu_poll_us();
extern "C" void hes_scanout_detach(void *);''')
    point = '        cost.point(1);'
    text = one(text, point, point + '''
        cost.reused=source && source==hesCopyView.previous;''')
    # Only a successfully programmed full private copy with another
    # validated request is eligible. All other paths release immediately.
    before = '                    shadowValid=false;\n                    OSSafeReleaseNULL(source);'
    text = one(text, before, '''                    hesCopyView.take(source,regionSync && vsyncHz==120,validatedCount());
''' + before)
    # A BGRA fallback can use the same asynchronous latch as the private
    # FP16 conversion. The two private slots are both in the boot format.
    point = '            recordWork(false);\n            if(hes_dpu_commit(bgraScan)){'
    text = one(text, point, '''            if(hesBgraDirect && source->getLength()==length && hesFlipTimer &&
               !hesSubmission.request && isValidated(request) && request==pendingSwapRequest() &&
               hes_dpu_submit(bgraScan)){
                const auto programmed=mach_absolute_time();
                hesFlow.offer(traceId(request),validatedMachAt(request),cost.t[0],programmed,
                              hesRead.stamp.id,vsyncHz);
                recordWork(true);
                transferred=true;
                hesSubmission={request,bgraScan,traceId(request),length,copyStart,programmed,0,0,0,false};
                hesCopyView.take(source,true,validatedCount());
                OSSafeReleaseNULL(source);
                countFormat(8);obsPath(4);
                hesPollFlip();
                return;
            }
''' + point)
    anchor = '        cost.point(0);'
    return one(text, anchor, anchor + '''
        // As in Baldur's native panel path, offer full-size linear BGRA
        // before any CPU mapping. Never reinterpret a padded or tiled view.
        const bool hesNative=primary && nativeFull && !gpuBypass &&
            width==1440 && height==2304 && surfW==width && surfH==height &&
            video.v_rowBytes==5760 && length==1440ull*2304*4 &&
            memory->getLength()==allocation && vsyncHz==120;
        const bool hesBgraDirect=hesNative && nativeBgra(format,planes) &&
            sourceStride==5760 && allocation==length;
        const bool hesHalfDirect=hesNative && half && format==0x52476841 && !planes &&
            sourceStride==11520 && allocation==2*length;
        if((hesBgraDirect || hesHalfDirect) && hesFlipTimer && hesLeaseTimer &&
           !hesSubmission.request && isValidated(request) && request==pendingSwapRequest()){
            unsigned sourceId=0;
            if(hes_dpu_borrow(surface,memory,hesLeaseTimer,&sourceId)){
                const uint64_t programmed=mach_absolute_time();
                hesPending={};
                __atomic_store_n(hes_present_counts+5,0u,__ATOMIC_RELAXED);
                hesStage.invalidate();
                noteScanTaken(request,memory);
                shadowValid=false;transferred=true;
                hesFlow.offer(traceId(request),validatedMachAt(request),cost.t[0],programmed,sourceId,vsyncHz);
                hesSubmission={request,nullptr,traceId(request),length,0,programmed,0,0,0,false};
                countFormat(5);
                hesPollFlip();
                return;
            }
        }''')


def phase_costs(text):
    """Keep only homogeneous windows of completed CPU conversions on the primary work loop."""
    block = Path(__file__).with_name('HesFrameCost.h').read_text()
    anchor = '        IOMemoryMap *source=memory->map(kIOMapAnywhere|kIOMapReadOnly|kIOMapCopybackCache);'
    text = one(text, anchor, '''        HesFrameCost cost{};
        cost.point(0);
''' + anchor + '''
        cost.point(1);''')
    anchor = '        const unsigned copyId=hesCopies+1;'
    text = one(text, anchor, '        cost.point(2);\n' + anchor)
    anchor = '        flush_dcache64((addr64_t)source->getVirtualAddress(),(unsigned)source->getLength(),false);'
    text = one(text, anchor, '''        cost.point(3);
''' + anchor + '''
        cost.point(4);
        auto recordWork=[&](bool async){
            const unsigned path=unsigned(half)|(unsigned(!nativeFull)<<1)|(unsigned(async)<<2);
            cost.record(path,srcRect[2],srcRect[3],sourceStride);
        };''')
    for anchor in ('            const int blitted=native_legacy_blit_scaled(',
                   '            if(!(convertHalfRows(hesTarget,bootMapping->getLength(),video.v_rowBytes,',
                   '            if(!native_legacy_copy_pixels(bgraScan,length,video.v_rowBytes,'):
        text = one(text, anchor, '            cost.point(5);\n' + anchor)
    for anchor in ('            if(scaledScan && !hesStable())return;',
                   '            const uint64_t hesStart=hesTiming?mach_absolute_time():0;',
                   '            if(!hesStable())return;\n            if(hes_dpu_commit(bgraScan)){'):
        text = one(text, anchor, '            cost.point(6);\n' + anchor)
    for anchor, call in (
        ('            if(!scaledScan || !hes_dpu_commit(scaledScan)){','if(scaledScan)recordWork(false);'),
        ('                scanned=hes_dpu_commit(scan);','recordWork(false);'),
        ('            if(hes_dpu_commit(bgraScan)){','recordWork(false);'),
        ('                    hesSubmission={request,scan,traceId(request)', 'recordWork(true);')):
        indent = anchor[:len(anchor)-len(anchor.lstrip())]
        text = one(text, anchor, indent + call + '\n' + anchor)
    # Only the serialized primary path writes the totals.
    anchor = '// Integer-only conversion for the presenter'
    text = one(text, anchor, block + '\n' + anchor)
    if os.getenv('HES_REGION_SYNC') == '1':
        text = grouped_sync(text)
    if os.getenv('HES_FRAME_FLOW') == '1':
        text = frame_flow(text)
    if os.getenv('HES_GUARDED_SCANOUT') == '1':
        text = guarded_scanout(text)
        if os.getenv('HES_GPU_PRESENT') == '1':
            text = gpu_present(text)
    return text


def inject(text):
    text = grouped_rows(text)
    text = one(text, 'sourceStride,width,height,hesTiming))) {',
               'sourceStride,width,height,hesTiming,scan && fullLinear))) {')
    text = '''extern "C" bool hes_dpu_submit(unsigned *);
extern "C" int hes_dpu_poll(bool);
''' + text
    members = Path(__file__).with_name('HesFlipTimer.inc').read_text()
    if os.getenv('HES_DAILY')=='1':
        text='extern "C" unsigned hes_daily_tick();\nextern "C" void hes_daily_stop();\n'+text
        members=Path(__file__).with_name('HesDailyTimer.inc').read_text()+members
        if os.getenv('HES_BLANK_PACE')=='1':
            header=Path(__file__).with_name('HesBlankPace.h').resolve()
            text=f'#define HES_BLANK_PACE 1\n#include "{header}"\nextern "C" unsigned hes_panel_blanked;\n'+text
            # Gate only valid, non-blank heads. The original validated queue
            # retains the surface and the original code checks every fence.
            anchor='        if(presentNotDue(request))return;'
            text=one(text,anchor,anchor+'''
        if(hesKeyTimer && hesBlank.hidden){
            OSObject *offscreen=nullptr;
            memcpy(&offscreen,reinterpret_cast<const unsigned char *>(request)+kRequestSurfaces,sizeof(offscreen));
            if(offscreen && hesBlank.defer(traceId(request),hesBlankMs()))return;
        }''')
        members=one(members,'        hesFlipTimer=timer;', '        hesFlipTimer=timer;\n        hesStartDaily(loop);')
        members=one(members,'            d->hesCancelFlip();','            d->hesStopDaily();\n            d->hesCancelFlip();')
    text = one(text, '    HesPendingFrame hesPending{};', members + '    HesPendingFrame hesPending{};')
    text = one(text, '        vsyncHz=hz;vsyncTimer=timer;',
               '        hesStartFlipTimer(loop);\n        vsyncHz=hz;vsyncTimer=timer;')
    text = one(text, '    void stopVsync() {', '    void stopVsync() {\n        hesStopFlipTimer();')
    text = one(text, '    void kickOnce() {', '    void kickOnce() {\n        if(hesSubmission.request)return;')
    text = one(text, '    void clear_up_swap_queue_gated() override {',
               '''    void clear_up_swap_queue_gated() override {
        if(hesSubmission.request || transferred || validatedCount()){
            char line[80];
            snprintf(line,sizeof line,"MARK DPU CANCEL %u %u %u %u",
                unsigned(hesSubmission.request!=nullptr),unsigned(transferred),
                validatedCount(),unsigned(timedKickDeferred));
            hes_record(line);
        }
        hesCancelFlip();''')
    text = one(text, '                scanned=hes_dpu_commit(scan);', '''                if(fullLinear && sourceStride==11520 && allocation==length*2 &&
                   length==1440ull*2304*4 && hesFlipTimer && !hesSubmission.request &&
                   isValidated(request) && request==pendingSwapRequest() && hes_dpu_submit(scan)){
                    transferred=true;
                    hesSubmission={request,scan,traceId(request),length,copyStart,hesStart,0,hesTiming,0,hesSample};
                    shadowValid=false;
                    OSSafeReleaseNULL(source);
                    countFormat(9);
                    obsPath(5);
                    hesPollFlip();
                    return;
                }
                scanned=hes_dpu_commit(scan);''')
    assert text.index('if(!hesStable())return;', text.index('uint32_t *scan=')) < text.index('hes_dpu_submit(scan)')
    if os.getenv('HES_EDGE_PRESENT')=='1':
        text=phase_costs(text)
    # guarded_scanout() inside phase_costs adds both measured-rate guards.
    if os.getenv('HES_HD224_165')=='1':
        if text.count('vsyncHz==120')!=2:
            raise ValueError('165 Hz requires both measured-rate paths')
        allowed='(vsyncHz==120 || vsyncHz==165)'
        if os.getenv('HES_DFPS')=='1':
            allowed='('+allowed+' || vsyncHz==90 || vsyncHz==185 || vsyncHz==240 || (vsyncHz==60 && hes_dfps_slow()))'
        text=text.replace('vsyncHz==120',allowed)
        # Publish only the primary's selected, validated notification rate.
        # The boot argument and the idle DSI transfer interval are unsuitable.
        text='extern "C" int hes_compositor_hz;\n'+text
        init='        vsyncHz=hz;vsyncTimer=timer;'
        text=one(text,init,init+'''
        __atomic_store_n(&hes_compositor_hz,int(hz),__ATOMIC_RELEASE);
        ''')
    return text
