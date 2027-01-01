"""Build HES touch code with the same XNU recipe as the display."""
from pathlib import Path
import os,sys,tempfile
root=Path(__file__).resolve().parents[2]
local=root/'hes/package'

def build_als(ns):
    """Use Sheng's 26C5035r sensor class, interface and ABI checks together."""
    import json
    srcdir=root/'sheng/scripts'
    script=(srcdir/'build-gop-legacy-display-27.py').read_text()
    out=ns['touch_out']/'als-hid'
    out.mkdir()
    def part(a,b):
        assert script.count(a)==1
        start=script.index(a)
        return script[start:script.index(b,start)]
    env=dict(ns,ALS_HID_DIR=out,json=json,ALS_HID_ABI_PATH=srcdir/'hid-event-service-26C5035r.json')
    # Reuse the touch service's pinned IOHIDFamily headers, slide and
    # compiler. Only the missing event types come from Sheng's adapter.
    types=part('    als_hid_inc = ALS_HID_DIR', '    als_hid_command, i =')
    exec('if True:\n'+types,env)
    name='ShengAlsHidService'
    obj=out/(name+'.o')
    source=out/(name+'.cpp')
    source.write_text('typedef unsigned char Byte;\n'+(root/'sheng/package'/source.name).read_text())
    ns['compile_cpp'](source,obj,(*ns['hid_cflags'],'-I',str(out/'include'),
                                 '-I',str(root/'sheng/package')))
    verify=part('    als_hid_raw = (ALS_HID_DIR', "    for stem in ('als-hid-bindings'")
    exec('if True:\n'+verify,env)
    assert env['als_hid_vtables'] and env['als_hid_bindings']
    late=out/(name+'.late.o')
    ns['make_late'](ns['objcopy'],obj,late,name+'.cpp')
    linked=[late]
    for stem in ('als-hid-bindings','als-hid-addresses'):
        linked.append(out/(stem+'.o'))
        ns['assemble'](out/(stem+'.S'),linked[-1])
    print('HES native ALS service verified',len(env['als_hid_slots']),'slots',len(env['als_hid_bindings']),'bindings')
    return linked

def observe_reports(src):
    # Record exactly what reached the report path, including timer retries.
    # Reading native_touch_count in the completion callback would race the
    # next frame and would not count lifted slots in a mixed report.
    for old,extra in (
        ('extern "C" void native_hid_input_observed(unsigned,int);',
         'extern "C" unsigned hes_hid_was_paired();\nextern "C" void hes_hid_idle_lift(unsigned);\nextern "C" void hes_hid_report(unsigned,unsigned,unsigned,int,unsigned);'),
        ('report[1+TOUCH_FINGERS*6]=(unsigned char)slot;',
         'const unsigned hesPaired=hes_hid_was_paired();'),
        ('native_hid_input_observed(6,result);',
         'hes_hid_report(hesPaired,downCount,slot,result,before);')):
        if src.count(old)!=1:raise ValueError('HID report path changed')
        src=src.replace(old,old+'\n'+extra)
    return src

def hid_source(src):
    src=observe_reports(src)
    def once(old,new):
        nonlocal src
        if src.count(old)!=1:raise ValueError('HID source changed: '+old.splitlines()[0].strip())
        src=src.replace(old,new)

    # A contact can precede publication by seconds. Request the latest
    # sequence on the HID work loop, never send a saved tap from the registry
    # callback. The existing timer also covers late IOHIDEventService matches.
    once('                native_hid_live_checkpoint(self);\n                break;',
        '''                native_hid_live_checkpoint(self);
                if(self->timer && (__atomic_load_n(&native_touch_count,__ATOMIC_ACQUIRE) ||
                   __atomic_load_n(&self->hasActiveSlots,__ATOMIC_ACQUIRE)))
                    self->timer->setTimeoutMS(1);
                break;''')
    once('if(!slot){self->lastSeq=before;self->touchRetry=false;return;}',
         'if(!slot){self->lastSeq=before;self->touchRetry=false;hes_hid_idle_lift(before);return;}')
    once('        if(!self->hasEventDriverCached())return;',
        '''        if(!self->hasEventDriverCached()) {
            const auto seq=__atomic_load_n(&native_touch_seq,__ATOMIC_ACQUIRE);
            self->touchRetry=__atomic_load_n(&native_touch_count,__ATOMIC_ACQUIRE) ||
                             __atomic_load_n(&self->hasActiveSlots,__ATOMIC_ACQUIRE);
            if(!self->touchRetry && !(seq&1) &&
               seq==__atomic_load_n(&native_touch_seq,__ATOMIC_ACQUIRE))hes_hid_idle_lift(seq);
            return;
        }''')
    # The HES producer already discards idle frames. A lift must enter the
    # loop even while the timer is still delivering a previous down.
    once('''        if(__atomic_load_n(&native_touch_count,__ATOMIC_ACQUIRE)==0 &&
           !__atomic_load_n(&self->hasActiveSlots,__ATOMIC_ACQUIRE))return;
''','')
    once('checked lock-free in touchNotify.', 'checked during attachment.')
    mirror='__atomic_store_n(&self->hasActiveSlots,downCount>0?1u:0u,__ATOMIC_RELEASE);'
    once('        '+mirror+'\n','')
    commit='            self->lastSeq=before;\n            self->touchRetry=false;'
    once(commit,commit+'\n            '+mirror+
         '\n            if(!downCount)hes_hid_idle_lift(before);')
    # A failed lift may have no following IRQ. Retry promptly while attached,
    # then back off so a detached or broken service cannot spin.
    if os.getenv('HES_RMY_TOUCH')!='1':
        once('    bool touchRetry=false;', '    bool touchRetry=false;\n    unsigned retryRound=0;')
        once('        self->touchSend();\n        if(self->touchOnly',
             '        self->retryRound=0;\n        self->touchSend();\n        if(self->touchOnly')
        once('            if(self->touchRetry)source->setTimeoutMS(1000);',
             """            if(self->touchRetry){
                    const unsigned ms=self->retryRound<4 ? 16u<<self->retryRound : 1000u;
                    if(self->retryRound<4)++self->retryRound;
                    source->setTimeoutMS(ms);
                }else self->retryRound=0;""")
    match='entry->metaCast("IOHIDEventDriver")'
    once(match,'('+match+' || entry->metaCast("IOHIDEventService"))')
    # macOS defaults to a separate digitizer. Respect an explicit split=0.
    opt='touchEnabled=!touchOnly && split!=1 && PE_parse_boot_argn("touch-hid",&touch,sizeof(touch)) && touch==1;'
    once(opt,'touchEnabled=!touchOnly && split!=1 && (!PE_parse_boot_argn("touch-hid",&touch,sizeof(touch)) || touch==1);')
    # The split HES digitizer is a physical Goodix device on GENI SPI.
    # Daily Goodix uses the separate SPMI Consumer Control service. Legacy
    # probes retain their virtual keyboard. Neither path presents a USB mouse.
    once('if (touchOnly) return OSString::withCString("Virtual");',
         'if (touchOnly) return OSString::withCString("SPI");')
    if os.getenv('HES_HID_SLOT_IDS')=='1':
        # All sources on this board have already passed hes::valid (0..9).
        # Keep tracking, previous IDs and retries in the original domain.
        # Encode only the outgoing report, including explicit tip-ups.
        once('#define TOUCH_FINGERS 10','''#define TOUCH_FINGERS 10
extern "C" __attribute__((noinline)) void hes_hid_wire_ids(unsigned char *report,unsigned slots){
    if(slots>TOUCH_FINGERS)return;
    for(unsigned i=0;i<slots;++i)++report[2+6*i];
}''')
        once('report[1+TOUCH_FINGERS*6]=(unsigned char)slot;',
             '''report[1+TOUCH_FINGERS*6]=(unsigned char)slot;
        hes_hid_wire_ids(report,slot);''')
    for before,after in [('30480','23040'),('20320','36864'),('3048','1440'),('2032','2304'),('Offline touch digitizer','HONOR WIN Pad Touch'),('Offline HID input probe','HONOR WIN Pad Input')]:
        src=src.replace(before,after)
    return 'typedef unsigned char Byte;\n'+src

def build(env):
    pkg=env['pkg']
    dest=env['out']/'touch'
    dest.mkdir(exist_ok=True)
    spi=root/'upstream/drivers/QcomGeniSpi'
    hid=root/'ShengHidInput'
    # Reuse only Iceland's OS-specific IOHIDDevice ABI adapter. No tablet
    # firmware, board constants, probe or power policy from Iceland.
    template=(pkg/'touch/build_touch.py').read_text()
    body=template[template.index('    # 3. Compile NativeHidInput'):template.index("    print(f'SUCCESS IcelandTouch")]
    import subprocess
    sdkdir=subprocess.check_output(['xcrun','--sdk','macosx','--show-sdk-path'],text=True).strip()
    body=body.replace("sdk_usr_hdr = tree / '.cache/fakeroot/usr/include'","sdk_usr_hdr = Path(sdkdir)/'usr/include'")
    body=body.replace("'-DNATIVE_HID_SOURCE_API=1',","'-DNATIVE_HID_SOURCE_API=1','-DXNU_TARGET_OS_OSX=1','-D__MACTYPES__','-idirafter',str(Path(sdkdir)/'System/Library/Frameworks/Kernel.framework/Headers'),'-I',str(hid),'-Wno-deprecated-declarations',")
    source=hid_source((hid/'NativeHidInput.cpp').read_text())
    if os.getenv('HES_DAILY')=='1' and os.getenv('HES_BALDUR_DESKTOP')=='1' and os.getenv('HES_REUSE_M6')=='1':
        source+='\n'+(local/'HesMotionHid.inc').read_text()+'\n'+(local/'HesHapticHid.inc').read_text()
    (dest/'NativeHidInput.cpp').write_text(source)
    # Refer links in a copied XNU build may still name the original volume.
    import runpy
    feed=runpy.run_path(str(local/'recipe.py'))['pinned_feed'](root,env['tree'],'IOHIDFamily')
    body=body.replace("(tree / 'refer/IOHIDFamily').resolve()", "feed")
    body=body.replace("for h in sorted(src_sub.glob('*.h')):", "for h in sorted(src_sub.glob('*.h')):\n            if h.name.startswith('._'): continue")
    ns=dict(env,feed=feed,abi_sha=env['abi']['kernelcache_sha256'],pure_target=env['PURE_TARGET'],
            touch_dir=local,touch_out=dest,sheng_hid=dest/'NativeHidInput.cpp',hid=hid,sdkdir=sdkdir)
    exec('if True:\n'+body,ns)
    objects=[dest/n for n in ('NativeHidInput.late.o','hid-bindings.o','hid-addresses.o')]
    # HES manual brightness uses no ambient-light HID service.
    flags=('-I',str(spi),'-I',str(root/'sheng/package'),'-I',str(local),
           '-I',str(pkg/'touch'),'-DHES_GOODIX=1')
    if os.getenv('HES_TABLET_UI')=='1':flags+=('-DHES_TABLET_UI=1',)
    if os.getenv('HES_INTERACTIVE_CPU')=='1':flags+=('-DHES_INTERACTIVE_CPU=1',)
    if os.getenv('HES_UI_MEMLAT')=='1':flags+=('-DHES_UI_MEMLAT=1',)
    if os.getenv('HES_RMY_TOUCH')=='1':flags+=('-DHES_RMY_TOUCH=1',)
    if os.getenv('HES_AUTO_LOGIN')=='1':
        flags+=('-DHES_TOUCH_AFTER_DESKTOP=1',)
    if os.getenv('HES_JOINT_USB')=='1':
        flags+=('-DHES_TOUCH_GPI=1',)
        if os.getenv('HES_TOUCH_DIAG')=='1':
            flags+=('-DHES_TOUCH_DIAG=1',)
            for option in ('HES_HID_QUEUE_DIAG','HES_HID_SLOT_IDS','HES_TOUCH_STABILITY','HES_TOUCH_QUIET_START','HES_DRAG_GUARD','HES_TOUCH_TRACK','HES_AFE_AUDIT','HES_AFE_PAIR'):
                if os.getenv(option)=='1':
                    flags+=('-D'+option+'=1',)
    if os.getenv('HES_DAILY')=='1':flags+=('-DHES_DAILY=1',)
    if os.getenv('HES_ALB_DAILY')=='1':flags+=('-DHES_IRQ_DRAIN=1',)
    for src in (spi/'GeniSpi.c',root/'sheng/package/QcomRpmh.c'):
        obj=dest/(src.stem+'.o')
        env['compile_c'](src,obj,flags)
        objects.append(obj)
    for name in ('HesInput','HesTouch','HesGoodix','HesThp','HesTouchBoard'):
        obj=dest/(name+'.o')
        env['compile_cpp'](local/(name+'.cpp'),obj,flags)
        objects.append(obj)
    return objects

if __name__=='__main__':
    pkg=root/'iceland/package'
    builder=pkg/'build-iceland-legacy-display.py'
    tree=next(root.glob('upstream/out/hes/*/*/tree'))
    os.environ['PATH']='/opt/homebrew/opt/llvm/bin:'+os.environ['PATH']
    os.environ['DEVELOPER_DIR']='/Applications/Xcode.app/Contents/Developer'
    os.environ['CCC_OVERRIDE_OPTIONS']='#+-Wno-incompatible-sysroot x-Wno-unused-but-set-global'
    with tempfile.TemporaryDirectory(dir=root/'private') as tmp:
        sys.argv=[str(builder),'--tree',str(tree),'--device',str(pkg.parent)]
        code=builder.read_text().split('    renames = []')[0]
        code=code.replace("out = tree / 'build/native-legacy-display'",'out = Path(tmp)')
        import runpy
        code=runpy.run_path(str(local/'recipe.py'))['relocate'](code,root,True)
        exec(code+'    print(build(dict(globals(),**locals())))\nmain()\n',dict(globals(),__file__=str(builder)))
