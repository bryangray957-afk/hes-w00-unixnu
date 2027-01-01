"""26C5035r IOMFB queue ownership and the active digital display mode."""
from pathlib import Path
import re

BASE=Path(__file__).with_name('HesFramebufferBase.h')
ROLE={
    'isMainDisplay':'is_main_display', 'setDisplayDevice':'set_display_device',
    'getDotPitch':'get_dot_pitch', 'setDigitalOutMode':'set_digital_out_mode',
    'setNotifyTagMaskGated':'set_notify_tag_mask_gated', 'supportedFrameInfo':'supported_frame_info',
    'setGammaTable':'set_gamma_table', 'setColorRemapMode':'set_color_remap_mode',
    'getColorRemapMode':'get_color_remap_mode',
}


def bind(abi):
    # Keep the verified slot names, method ABI and original binding from the
    # generated 26C5035r manifest. The local adapter only changes their roles.
    if (abi['build']!='26C5035r' or abi['methods'].get('cancelSwapsAfterTimeout')!=470 or
        471 in abi['methods'].values() or 471 in abi['leaves'] or
        abi['slots'][471][0]!='0xfffffe000ac26dbc'):
        raise ValueError('unexpected HES display queue ABI')
    del abi['methods']['cancelSwapsAfterTimeout'],abi['prototypes']['cancelSwapsAfterTimeout']
    for i,old,new,ret in ((470,'cancelSwapsAfterTimeout','are_timings_enabled','bool'),
                          (471,'opaque471','clear_up_swap_queue_gated','void')):
        name,suffix=abi['names'][old]
        if not name.startswith(f'opaque{i}_') or suffix!='Ev':
            raise ValueError(f'unexpected display method {i}')
        abi['methods'][new]=i
        abi['prototypes'][new]=f'{ret} {new}()'
        abi['names'][new]=abi['names'].pop(old)
    # Overriding 471 removes the inherited reference in the derived vtable.
    # Keep the qualified call to the family's original queue cleanup.
    ref=f'__ZN25IOMobileFramebufferLegacy{len(name)}{name}{suffix}'
    if abi['bindings'].setdefault(ref,abi['slots'][471][0])!=abi['slots'][471][0]:
        raise ValueError('conflicting display queue binding')
    # The released family retains the symbol and exact signature of
    # IOMobileFramebufferLegacy::get_block(task *,...) const. Use it
    # directly so Clang verifies the target ABI with the rest of the table.
    if (abi['slots'][333]!=['0xfffffe000ac336f0','0x9f0'] or
        333 in abi['methods'].values() or 333 in abi['leaves']):
        raise ValueError('unexpected HES display mode ABI')
    # get_block is introduced by IOMobileFramebuffer. Preserve that real
    # inheritance boundary, including every method preceding it. The
    # remaining unclassified tail stays on the existing generated recipe.
    decls=re.findall(r'(?m)^    virtual (.*);$',BASE.read_text())
    if abi['base_slots']!=272 or len(decls)!=62 or ' get_block(' not in decls[-1]:
        raise ValueError('unexpected IOMobileFramebuffer prefix')
    roles={i:k for k,i in abi['methods'].items() if 272<=i<=333}
    if set(roles.values())!=set(ROLE):
        raise ValueError('unexpected legacy display roles')
    for slot,decl in enumerate(decls,272):
        role=roles.get(slot,f'opaque{slot}')
        name=decl.split('(')[0].split()[-1]
        if role in ROLE:
            if name!=ROLE[role]:raise ValueError(f'wrong role {role} in slot {slot}')
            del abi['methods'][role],abi['prototypes'][role]
        del abi['names'][role]
        abi['methods'][name]=slot
        pure=abi['slots'][slot][0]==abi['pure_target']
        abi['prototypes'][name]=decl.removesuffix(' = 0')+' override'+(' = 0' if pure else '')


def typed(text):
    changes={
        'bool isMainDisplay() override':'bool isMainDisplay() const override',
        'setGammaTable(void *)':'setGammaTable(IOMFBGammaTable *)',
        'setColorRemapMode(uint32_t mode)':'setColorRemapMode(DisplayColorRemapMode mode)',
        'getColorRemapMode(uint32_t *mode) override':'getColorRemapMode(DisplayColorRemapMode *mode) const override',
        '*mode=colorRemapMode;':'*mode=static_cast<DisplayColorRemapMode>(colorRemapMode);',
        'setNotifyTagMaskGated(uint32_t type,void *request,':
            'setNotifyTagMaskGated(IOMFB_NotificationType type,IOMFBNotifyRequest *request,',
        'static_cast<unsigned char *>(request)+kNotifyMask':
            'reinterpret_cast<unsigned char *>(request)+kNotifyMask',
        'uint32_t *count,char *key,uint32_t *mask) override':
            'uint32_t *count,char (*key)[64],uint32_t *mask) override',
    }
    for old,new in changes.items():
        if text.count(old)!=1:raise ValueError(f'unexpected IOMFB signature {old}')
        text=text.replace(old,new)
    for role,name in ROLE.items():
        text=re.sub(r'\b'+role+r'(?=\()',name,text)
    return text


def inject(text):
    # Same single mode as publishDisplayAttributes, including when HD224
    # falls back to 60 Hz. Only the primary keeps this fixed boot mapping.
    timing='setProperty("TimingElements",timings) && '
    setter='    IOReturn setDigitalOutMode(uint32_t colorID,uint32_t timingID) override {'
    compressed='!putNumber(source,"IOMFBMaxCompressedSizeInBytes",0)'
    if any(text.count(a)!=1 for a in (timing,setter,compressed)):
        raise ValueError('unexpected HES display mode publication')
    text=text.replace(compressed,compressed+''' ||
               !putNumber(source,"IOMFBCompressionSupport",0) ||
               !putNumber(source,"IOMFBAsyncRGBCompressionSupport",0)''')
    text=text.replace(timing,timing+'''setProperty("PreferredTimingElements",timings) &&
                 (!primary || setDigitalOutMode(kDisplayColorID,kDisplayTimingID)==kIOReturnSuccess) &&
                 ''')
    text=text.replace(setter,'''    IOReturn get_block(task_t,uint32_t block,uint32_t offset,const uint64_t *,uint32_t count,
                       uint8_t *out,size_t size) const override {
        if(block!=65)return kIOReturnUnsupported;
        const uint32_t mode[11]={0,uint32_t(kDisplayColorID),uint32_t(kDisplayTimingID)};
        if(offset || count || !out || size!=sizeof mode)return kIOReturnBadArgument;
        if(!primary || !bootMapping)return kIOReturnNotReady;
        memcpy(out,mode,sizeof mode);
        return kIOReturnSuccess;
    }
'''+setter)
    return queue_abi(text)


def queue_abi(text):
    # GopFramebuffer c24022f. The no-client query can run twice while a
    # swap is in flight. Only the adjacent void method owns cancellation.
    start=text.index('    // swap_wait_gated gives up on a swap')
    body=text.index('        native_legacy_swap_timeouts=',start)
    stop=text.index('#if defined(NATIVE_LEGACY_MACOS)',body)
    end=text.index('\n    }\n#endif',stop)
    reset=text[body:stop]
    if (text.count('bool cancelSwapsAfterTimeout() override')!=1 or
        reset.count('snapshotPin.cancelPendingWork();')!=1 or
        reset.count('timedKickDeferred=false;')!=1 or
        'are_timings_enabled' not in text[stop:end]):
        raise ValueError('unexpected HES swap cleanup')
    return typed(text[:start]+'''    // 26C5035r slots 470 (query) and 471 (gated cancellation).
    bool are_timings_enabled() override { return false; }
    void clear_up_swap_queue_gated() override {
'''+reset+'''        IOMobileFramebufferLegacy::clear_up_swap_queue_gated();'''+text[end:])
