"""Offline HES E9 release audit. No device or flash operations."""
from pathlib import Path
import hashlib, os, runpy, shutil, struct, subprocess, sys, tempfile, tomllib
import hes_lzma
import hes_iceland_display
from hes_metal_submit import desktop_version
if not __debug__: raise SystemExit('run without -O')
root=Path(__file__).resolve().parents[2]
os.chdir(root)
shim_python=Path(os.environ.get('HES_SHIM_PYTHON',root/'private/shim-test/bin/python'))
os.umask(0o077)
build=Path(sys.argv[1]).resolve()
paced=os.getenv('HES_M5_PACE')=='1'
overlap=os.getenv('HES_WS_OVERLAP')=='1'
desktop_rate='hes_desktop_rate' if paced else 'hes_hd224_rate'
high_panel=os.getenv('HES_HD224_165')=='1'
assert (build/'status').read_text().strip()=='verified'
out=build/'hes-d121'
work=build/'d121-work'
release=build/'release'
release.mkdir(exist_ok=True)
def digest(p):
    with p.open('rb') as f:return hashlib.file_digest(f,'sha256').hexdigest()
import json,re
page_size=json.loads((work/'kernel.json').read_text())['page_size']
assert page_size in (4096,16384) and page_size==int(os.getenv('HES_PAGE_SIZE','4096'))
if page_size==16384:
    print('Experimental 16K image. HES-W00 reports TGran16=0. Hardware compatibility unverified.',flush=True)
sys.path.insert(0,str(root/'upstream/kits/XnuPrelink'))
from kc_image import Image
kernel=work/'kernel.macho'
native=Image(kernel.read_bytes())
symbols=subprocess.check_output(['xcrun','nm',kernel],text=True)
# arm64 copyinstr stores through x3 unconditionally. Check the linked syscall
# probes for a stack length pointer, including the 256-byte GPU pathname.
def check_copyinstr(native, symbols):
    def sym(name):
        return int(re.search(r'(?m)^([0-9a-f]+) S _'+name+r'$',symbols)[1],16)
    target=sym('copyinstr')
    calls=0
    gpu=False
    for pc in range(sym('unix_syscall'),sym('unix_syscall_return'),4):
        word=int.from_bytes(native.read(pc,4),'little')
        if word != (0x94000000 | (((target-pc)//4)&0x3ffffff)):
            continue
        prev=struct.unpack('<5I',native.read(pc-20,20))
        assert any((op & 0xffc003ff)==0x910003e3 for op in prev),f'copyinstr length pointer missing at {pc:#x}'
        assert not any(op in (0xd2800003,0x52800003,0xaa1f03e3) for op in prev),f'null copyinstr length at {pc:#x}'
        calls+=1
        gpu |= 0x52802002 in prev
    assert calls and gpu, 'GPU copyinstr call not found'
    print(f'Checked {calls} syscall copyinstr length pointers',flush=True)
check_copyinstr(native,symbols)
for name in ('hes_ws_state','hes_ws_count','hes_ws_line','hes_ws_abort','hes_ws_abort_state','hes_ws_trace','hes_ws_trace_state'):
    assert re.search(r'(?m)^[0-9a-f]+ [A-Za-z] _'+name+r'$',symbols),name
addr=int(re.search(r'(?m)^([0-9a-f]+) S _arm_hardware_page_size$',symbols)[1],16)
assert int.from_bytes(native.read(addr,4),'little')==page_size
assert all((seg['va']|seg['size']|seg['fileoff'])%page_size==0 for seg in native.segments)
# PAGE_SHIFT guards can silently eliminate root publication even if all
# external symbols link. Check the final fileset, not just archive inputs.
read_addr=int(re.search(r'(?m)^([0-9a-f]+) S _hesReadPages$',symbols)[1],16)
# MCQ can be inlined between the two counter reads. Limit inspection to
# this symbol, never count a timer read from a neighbouring function.
read_end=min(addr for addr in (int(x,16) for x in re.findall(r'(?m)^([0-9a-f]+) [SsTt] ',symbols)) if addr>read_addr)
length=read_end-read_addr
assert 16<=length<=32768 and not length%4, 'unexpected hesReadPages size'
body=struct.unpack(f'<{length//4}I',native.read(read_addr,length))
assert 0xd65f03c0 not in body[:4], 'hesReadPages compiled to an early return'
for name in ('diskLock','hesRootReady','jointWorker','hesReadOps','storageReads'):
    assert name in symbols,name
if os.getenv('HES_GOODIX')=='0' and os.getenv('HES_NO_PIXEL_PROBES')=='1':
    assert not {'_hes_touch_boot','_hes_touch_frame','_hes_start_digitizer'}.intersection(symbols.split())
    assert not (work/'display/touch/HesTouchBoard.o').exists()
    assert '_hes_present_counts' in symbols.split()
    for obj in ('NativeLegacyDisplay.o','IcelandLegacyDisplayProbe.o'):
        assert '_hes_present_counts' in subprocess.check_output(['nm','-u',work/'display'/obj],text=True).split()
    print('Goodix absent, presenter and USB retry counters linked')
if os.getenv('HES_AFE_PAIR')=='1':
    assert b'MARK THP AFE PAIRED' in kernel.read_bytes()
    assert b'MARK THP AFE INPUT ONLY' not in kernel.read_bytes()
    assert '_hes_touch_frame' in subprocess.check_output(['nm','-u',work/'display/touch/HesThp.o'],text=True).split()
    print('Goodix paired mutual/self input and touch publication linked')
if os.getenv('HES_HID_SLOT_IDS')=='1':
    assert os.getenv('HES_AFE_PAIR')==os.getenv('HES_HID_QUEUE_DIAG')=='1'
    if os.getenv('HES_YK_DAILY')=='1':
        assert os.getenv('HES_DAILY')==os.getenv('HES_S1_FOUR_READS')==os.getenv('HES_FAST_PRESENT')=='1'
        assert os.getenv('HES_INTF_120')=='0' and os.getenv('HES_EDGE_PRESENT')=='0'
    else:
        assert os.getenv('HES_INTF_120')=='1' and os.getenv('HES_S1_FOUR_READS')!='1'
    assert '_hes_hid_wire_ids' in symbols.split() and b'MARK HIDACT ' in kernel.read_bytes()
    hid=work/'display/touch/NativeHidInput.cpp'
    assert 'hes_hid_wire_ids(report,slot);' in hid.read_text()
    assert 'if (touchOnly) return OSString::withCString("SPI");' in hid.read_text()
    assert 'return OSString::withCString(touchOnly?"SPI":"Virtual");' in hid.read_text()
    subprocess.run([sys.executable,'-B',root/'hes/tests/touch_delivery.py',hid],check=True)
    print('Reserved digitizer padding ID, active IDs 1..10 and HID activity sampler linked')
if os.getenv('HES_AFE_AUDIT')=='1':
    assert b'MARK THP AFE INPUT ONLY' in kernel.read_bytes()
    assert b'MARK THP CMR TWO SCANS' not in kernel.read_bytes()
    print('Goodix AFE input only, touch delivery suppressed')
if os.getenv('HES_TOUCH_TRACK')=='1':
    assert b'MARK TRACK ms=' in kernel.read_bytes()
if os.getenv('HES_DRAG_GUARD')=='1':
    assert b'MARK DRAG ext=' in kernel.read_bytes()
    print('Goodix bounded single-finger drag guard linked')
if os.getenv('HES_EXEC_VOTE')=='1':
    assert os.getenv('HES_LAUNCH_IO')=='1' and '_hes_foreground_exec_tick' in symbols
    assert b'MARK EXECBOOST input=' in kernel.read_bytes()
    print('Cooldown gated application exec CPU vote linked')
if os.getenv('HES_BALANCED_DVFS')=='1':
    assert '#define HES_BALANCED_DVFS 1' in (work/'display/HesProbe.cpp').read_text()
    assert all(s in kernel.read_bytes() for s in (b'MARK OPP top=', b'MARK DVFS ms='))
    imports=set(subprocess.check_output(['nm','-u',work/'display/IcelandLegacyDisplayProbe.o'],text=True).split())
    assert {'_thread_get_perfcontrol_class','_current_thread'}<=imports
    target=int(re.search(r'(?m)^([0-9a-f]+) S _hesObserveReadClass$',symbols)[1],16)
    start=int(re.search(r'(?m)^([0-9a-f]+) S __ZN9HesWindow16doAsyncReadWrite',symbols)[1],16)
    end=min(int(a,16) for a in re.findall(r'(?m)^([0-9a-f]+) [SsTt] ',symbols) if int(a,16)>start)
    assert any(int.from_bytes(native.read(pc,4),'little')==(0x94000000|(((target-pc)//4)&0x3ffffff))
               for pc in range(start,end,4)), 'missing XNU submitter class observation'
    print('Desktop XNU read classes, CPU request limits and OPP diagnostics linked')
if os.getenv('HES_LAUNCH_IO')=='1':
    assert b'MARK LAUNCH input=' in kernel.read_bytes()
    print('Bounded input and storage CPU votes linked')
if os.getenv('HES_ICELAND_DVFS')=='1':
    probe=(work/'display/HesProbe.cpp').read_text()
    assert '#define HES_ICELAND_DVFS 1' in probe
    assert ('#define HES_WS_OVERLAP 1' in probe)==overlap
    assert ('#define HES_FRAME_BW 1' in probe)==(os.getenv('HES_FRAME_BW')=='1')
    assert ('#define HES_MOTION_GPU 1' in probe)==(os.getenv('HES_MOTION_GPU')=='1')
    assert ('#define HES_BLANK_PACE 1' in probe)==(os.getenv('HES_BLANK_PACE')=='1')
    assert ('#define HES_IDLE_POWER 1' in probe)==(os.getenv('HES_IDLE_POWER')=='1')
    assert ('#define HES_C4 1' in probe)==(os.getenv('HES_C4')=='1')
    if os.getenv('HES_IDLE_POWER')=='1':
        assert os.getenv('HES_BLANK_PACE')==os.getenv('HES_REUSE_M6')=='1'
        assert b'MARK OPP idle ms=' in (work/'display/IcelandLegacyDisplayProbe.o').read_bytes()
        print('HES confirmed stationary panel, firmware idle OPP and disk wake coalescing linked')
    if os.getenv('HES_FRAME_BW')=='1':
        assert overlap and os.getenv('HES_BALDUR_DVFS')!='1'
        assert b'MARK GMU DDR denied\0' in kernel.read_bytes()
        assert b'MARK GMU DDR ms=%u 422=%u 646=%u' in kernel.read_bytes()
        print('HES bounded DDR requests on 422/646 MHz UI votes and TSENS5 gate linked')
    if overlap:
        assert '_hesBackgroundSubmit' in symbols.split()
    assert ('#define HES_PRIME_FC 1' in probe)==(os.getenv('HES_PRIME_FC')=='1')
    assert '_hes_client_cpu_hint' in symbols.split()
    assert '_hes_client_cpu_hint' in subprocess.check_output(
        ['nm','-u',work/'display/HesBoardHooks.o'],text=True).split()
    assert b'MARK PDP fc=' in kernel.read_bytes()
    print('Canoe cluster policy and UI submissions linked, Prime FC probe',os.getenv('HES_PRIME_FC')=='1')
if os.getenv('HES_UI_POWER')=='1':
    assert '#define HES_UI_POWER 1' in (work/'display/HesProbe.cpp').read_text()
    assert all(n in symbols for n in ('_hes_gpu_ui_vote','_hesGmuUiVote'))
    assert '_hes_gpu_ui_vote' in subprocess.check_output(['nm','-u',work/'display/IcelandLegacyDisplayProbe.o'],text=True).split()
    desk=os.getenv('HES_BALDUR_DESKTOP')=='1'
    dvfs=os.getenv('HES_BALDUR_DVFS')=='1'
    probe=(work/'display/HesProbe.cpp').read_text()
    assert ('#define HES_BALDUR_DESKTOP 1' in probe)==desk
    assert ('#define HES_BALDUR_DVFS 1' in probe)==dvfs
    assert ('_hes_gpu_retired' in symbols.split())==desk
    assert ('_hes_retire_votes' in symbols.split())==(desk and not dvfs)
    motion=os.getenv('HES_MOTION_GPU')=='1'
    assert ('_hes_gpu_busy_ticks' in symbols.split())==(dvfs or motion)
    if motion:
        assert desk and not dvfs and all(os.getenv(k)=='1' for k in (
            'HES_FRAME_BW','HES_QUEUED_SCANOUT','HES_C4'))
        assert '_hes_gpu_busy_ticks' in subprocess.check_output(
            ['nm','-u',work/'display/IcelandLegacyDisplayProbe.o'],text=True).split()
        assert b'MARK GMU motion denied' in kernel.read_bytes()
        if os.getenv('HES_UI_MEMLAT')=='1':
            assert b'MARK GMU 826 denied' in kernel.read_bytes()
            assert b'MARK GMU STEP ms=' in kernel.read_bytes()
            assert b'MARK ROOT RATE ms=' in kernel.read_bytes()
            print('HES physical read demand and paired 826 MHz desktop vote linked')
        assert b'MARK GMU motion ms=' in kernel.read_bytes()
        assert {'_hes_gpu_take_motion','_hesGmuTagWS','_hes_ws_gpu_window','_hes_ws_cost_stamp'}<=set(symbols.split())
        assert b'MARK DPU RUN ' in kernel.read_bytes()
    for hook in ('_hes_gpu_posted',
                 '_baldur_cpu_idle_ticks','_hes_fp16_begin'):
        assert (hook in symbols.split())==dvfs,hook
    ui_memlat=os.getenv('HES_UI_MEMLAT')=='1'
    assert (b'MARK MEMLAT rc=' in kernel.read_bytes())==(dvfs or ui_memlat)
    if dvfs or ui_memlat:
        assert desk
        sys.path.insert(0,str(root/'hes/display'))
        import baldur_memlat
        assert (work/'display/HesBaldurMemlat.h').read_text()==baldur_memlat.render()
    if ui_memlat:
        assert not dvfs and motion and os.getenv('HES_UI_PASSES')=='1'
        assert os.getenv('HES_BLANK_PACE')=='1' and os.getenv('HES_BALANCED_DVFS')=='1'
        assert '#define HES_UI_MEMLAT 1' in (work/'display/HesProbe.cpp').read_text()
        assert b'MARK MEMLAT UI ' in kernel.read_bytes()
        if os.getenv('HES_TABLET_UI')=='1' and os.getenv('HES_WIDE_PASSES')=='1':
            for obj,hook in [('touch/HesInput.o','_hes_cpu_touch_phase'),
                             ('NativeLegacyDisplay.o','_hes_cpu_click_tick')]:
                assert hook in symbols.split() and hook in subprocess.check_output(
                    ['xcrun','nm','-u',work/'display'/obj],text=True).split(),hook
            assert b'MARK DPU CLICK ' in kernel.read_bytes()
            if os.getenv('HES_ORDERED_PREFIX')=='1':
                for hook in ('_hes_click_gpu','_hes_click_system'):
                    assert hook in symbols.split() and hook in subprocess.check_output(
                        ['xcrun','nm','-u',work/'display/NativeLegacyDisplay.o'],text=True).split(),hook
                for tag in (b'MARK DPU PATH ',b'MARK DPU TASK ',b'MARK DPU CA ',b'MARK USB LATE ATTACH'):
                    assert tag in kernel.read_bytes(),tag
                if os.getenv('HES_PARALLEL_RESET')=='1':
                    image=kernel.read_bytes()
                    ca_tag=b' p%llx.%llx.%llx.%llx g%x\0' if os.getenv('HES_DESKTOP_POOL')=='1' else b' t%llx\0' if os.getenv('HES_READY_TEXTURES')=='1' else b' w%llx\0'
                    assert all(tag in image for tag in (b'MARK DPU WCM 1\0',
                               b'MARK DPU WCM cached',b'MARK DPU WCM backing',ca_tag))
                    print('HES verified WC texture mapping and cached fallback linked')
            print('HES tap release, first validation and eight adjacent display intervals linked')
        print('HES 11 validated CPUCP memory monitors, interactive floor and balanced CPU policy')
    if dvfs:
        assert (work/'display/HesBaldurCpu.h').read_text()==baldur_memlat.render_cpu()
        assert '_baldur_cpu_idle_ticks' in symbols and '_recount_processor_usage' in symbols
    elif desk:
        from runpy import run_path
        render_cache=run_path(str(root/'hes/gpu/cache_lines.py'))['render']
        assert (root/'private/gpu/NativeAdrenoCpu.cpp').read_text()==render_cache(
            (root/'upstream/drivers/Adreno740/NativeAdrenoCpu.cpp').read_text(),
            vm16k=os.getenv('HES_VM16K')=='1')
        assert all(os.getenv('HES_'+k)=='1' for k in (
            'CPU_LOAD','INTERACTIVE_CPU','ICELAND_DVFS','BALANCED_DVFS',
            'PRIME_FC','LAUNCH_IO','EXEC_VOTE'))
        feedback=os.getenv('HES_FRAME_BW')=='1'
        for feature in ('FRAME_VOTE','PANEL_WAKE'):
            assert (os.getenv('HES_'+feature)=='1')==feedback
            assert (f'#define HES_{feature} 1' in probe)==feedback
        for key in ('_hes_gpu_panel_wake','_hes_gpu_frame_stamp'):
            assert (key in symbols.split())==feedback
        if feedback:
            assert '_hes_gpu_panel_wake' in subprocess.check_output(
                ['nm','-u',work/'display/HesDpu.o'],text=True).split()
            assert b'MARK GMU DDR ms=' in (work/'display/IcelandLegacyDisplayProbe.o').read_bytes()
            print('HES balanced',902 if motion else 646,'MHz ceiling, motion feedback and panel invalidation linked')
        else:
            print('VsgqZt balanced CPU and UI GPU votes with retirement retry, no Baldur DVFS, MEMLAT or panel/frame boosts')
if os.getenv('HES_CPU_LOAD')=='1':
    assert '#define HES_CPU_LOAD 1' in (work/'display/HesProbe.cpp').read_text()
    imports=set(subprocess.check_output(['nm','-u',work/'display/IcelandLegacyDisplayProbe.o'],text=True).split())
    assert {'_processor_array','_processor_cpu_load_info'} <= imports
    assert all(n in symbols for n in ('_processor_array','_processor_cpu_load_info'))
if os.getenv('HES_INTERACTIVE_CPU')=='1':
    assert '_hes_cpu_hint' in symbols
    if 'hes_ws_cpu_hint' in (work/'display/HesProbe.cpp').read_text():
        assert '_hes_ws_cpu_hint' in symbols
        assert '_hes_ws_cpu_hint' in subprocess.check_output(
            ['nm','-u',work/'display/HesBoardHooks.o'],text=True).split()
    assert '#define HES_INTERACTIVE_CPU 1' in (work/'display/HesProbe.cpp').read_text()
    for obj in ('HesBoardHooks.o','touch/HesInput.o'):
        assert '_hes_cpu_hint' in subprocess.check_output(['nm','-u',work/'display'/obj],text=True)
if os.getenv('HES_USB_FASTBOOT')=='1':
    from hes_fb_key import pairing
    assert os.getenv('HES_USB_SSH')!='1' and page_size==4096
    assert '#define HES_USB_FASTBOOT 1' in (work/'display/HesProbe.cpp').read_text()
    assert not (work/'display/HesFastbootKey.inc').exists()
    assert all('_'+name in symbols for name in ('hes_usb_fb_challenge','hes_usb_fb_valid',
        'hes_usb_fb_restart','hes_ram_page_take','hes_ram_page_give'))
    fb_image=kernel.read_bytes()
    assert fb_image.count(pairing())==1 and b'MARK DATAMAP physmap=1' in fb_image
    del fb_image
    print('HES paired USB Fastboot and mapped temporary Data linked OK')
if os.getenv('HES_USB_SSH')=='1':
    assert '_hes_ssh_exchange' in symbols and '_hes_ssh_close' in symbols
    assert '#define HES_USB_SSH 1' in (work/'display/HesProbe.cpp').read_text()
elif os.getenv('HES_USB_SSH')=='0':
    assert not any(n in symbols for n in ('_hes_ssh_exchange','_hes_ssh_close'))
    assert not (work/'display/HesSsh.o').exists()
    assert '#define HES_USB_SSH 1' not in (work/'display/HesProbe.cpp').read_text()
    assert all(n in symbols for n in ('_hes_usb_state','_hes_rank_scan','_hes_prime_stats','_hes_ws_activity')) if os.getenv('HES_PANEL')=='1' else True
if os.getenv('HES_DOCK_VISIBLE')=='1':
    assert os.getenv('HES_STORE_PROBE')=='1' and '_hes_dock_snapshot' in symbols
if os.getenv('HES_UFS_MCQ')=='1':
    assert os.getenv('HES_STORE_PROBE')=='1'
    assert all(n in symbols for n in ('CanoeIO9interrupt','CanoeMcq','hesIrqBound'))
    if os.getenv('HES_GENERIC_DMA')=='1':
        assert 'hesGenericDMA=true;' in (work/'display/HesProbe.cpp').read_text()
        target=int(re.search(r'(?m)^([0-9a-f]+) S _hesWideClient$',symbols)[1],16)
        start=int(re.search(r'(?m)^([0-9a-f]+) S __ZN9HesWindow7runRead',symbols)[1],16)
        end=min(int(a,16) for a in re.findall(r'(?m)^([0-9a-f]+) [SsTt] ',symbols) if int(a,16)>start)
        calls=sum(int.from_bytes(native.read(pc,4),'little')==(0x94000000|(((target-pc)//4)&0x3ffffff))
                  for pc in range(start,end,4))
        assert calls>=2,'missing paired or single UFS client DMA path'
        if os.getenv('HES_UFS_WIDE')=='1' and os.getenv('HES_QUIET_BOOT')=='1':
            assert 'hesUfsViews' in symbols,'missing pinned-page view counters'
        if os.getenv('HES_LOGIN_DIRECT')=='1':
            assert b'MARK LOGINIO ms=' in kernel.read_bytes()
            print('Bounded login storage policy linked')
        if os.getenv('HES_S1_FOUR_READS')=='1':
            assert b'MARK S1BATCH n=%u commands=%u leases=%u' in kernel.read_bytes()
            print('Four completed UFS reads with up to eight S1 ranges linked')
        if os.getenv('HES_STAGE_MEDIUM')=='1':
            medium=int(re.search(r'(?m)^([0-9a-f]+) S _hesWideMedium$',symbols)[1],16)
            assert any(int.from_bytes(native.read(pc,4),'little')==(0x94000000|(((medium-pc)//4)&0x3ffffff))
                       for pc in range(start,end,4))
            assert b'MARK STAGE tries=' in kernel.read_bytes()
            if os.getenv('HES_STAGE_TOUCH')=='1':
                assert b'MARK STAGEUI tries=' in kernel.read_bytes()
                print('Post-touch 15-28 page staging, separate counters and direct fallback linked')
            if os.getenv('HES_STAGE_STREAM')=='1':
                if os.getenv('HES_BALANCED_DVFS')=='1':
                    assert b'MARK UFS READ ms=%u pid=%d mib=%u' in kernel.read_bytes()
                stream=int(re.search(r'(?m)^([0-9a-f]+) S _hesWideStreamPair$',symbols)[1],16)
                assert any(int.from_bytes(native.read(pc,4),'little')==(0x94000000|(((stream-pc)//4)&0x3ffffff))
                           for pc in range(start,end,4))
                assert b'MARK STAGEPAIR tries=' in kernel.read_bytes()
                assert b'MARK METER2 q=' in kernel.read_bytes()
                print('Stream staging, paired loans and client fallback linked')
            print('Medium staged reads and direct fallback linked')
        print(f'UFS generic DMA enabled, {calls} linked client read sites',flush=True)
    if os.getenv('HES_UFS_PIN_ROUTES')=='1':
        assert 'CanoeRoutes5audit' in symbols
    if os.getenv('HES_UFS_IDLE_OPP')=='1':
        assert 'CanoeIdle' in symbols and 'CanoeIO4idle' in symbols
assert 'hesBusyTicks' in symbols and 'hesWorstTicks' in symbols
assert sum((word&~31)==0xd53be040 for word in body)>=2,'missing UFS timer reads'
print('Root publication, USB worker and compiled UFS read path verified',flush=True)
print('XNU hardware page and segment alignment verified',page_size,flush=True)
if page_size==16384:
    subprocess.run([shim_python,root/'hes/scripts/test-fb16.py',kernel],check=True)
bootname='HES-E9-4K-OD-boot_a.img'
args=tomllib.loads((work/'hes/board.toml').read_text())['payload']['kernel_args']
desktop='smp=1' in args
if desktop and page_size==4096 and os.getenv('HES_A840_ONLY')=='1':
    assert not any(x.partition('=')[0]=='kernel_stack_pages' for x in args)
    subprocess.run([shim_python,'-B',root/'hes/scripts/test-hes-stack.py',work],check=True)
if os.getenv('HES_ISOLATE_DEXT')=='1':
    assert [a for a in args if a.startswith('dk=')]==['dk=0x1001']
    print('DriverKit launch isolation verified')
elif os.getenv('HES_ISOLATE_DEXT')=='hid':
    assert [a for a in args if a.startswith(('dk=', 'hes-hid-only='))]==['hes-hid-only=1']
    assert all(s in kernel.read_bytes() for s in (b'hes-hid-only',b'MARK THP DEXT BEGIN',b'com.apple.driverkit.AppleUserHIDDrivers'))
    print('HID-only DriverKit launch policy verified')
if os.getenv('HES_QUIET_BOOT')=='1':
    menu=os.getenv('HES_BOOT_MENU')=='1'
    assert desktop and args.count('-v')==int(menu)
    assert all(k in symbols for k in ('hes_first_event','hesLockTicks','hesCopyTicks'))
    if os.getenv('HES_UFS_WIDE')=='1':
        assert all(name in symbols for name in ('_hesWideRead','_hesWideRelease','CanoeDispatch'))
        assert '_hes_timer_health' in symbols and b'MARK PMIC n=%u rc=%u retry=%u peak_ms=%u' in kernel.read_bytes()
    print(('Visible boot' if menu else 'Quiet boot')+' kernel args and timing counters verified')
edge=tomllib.loads((work/'hes/board.toml').read_text())['device_tree']['source'] in ('device:dts/hes-edge.dts','device:dts/hes-daily-edge.dts')
assert edge==('_sched_edge_dispatch' in symbols),'Edge scheduler and board mismatch'
assert not edge or desktop
assert [a for a in args if a.partition('=')[0]=='armcpu-edge']==(['armcpu-edge=1'] if edge else [])
if edge: assert '_armcpu_cpu_init_completed' in symbols
if os.getenv('HES_EDGE_INPUT')=='1':
    assert edge and '_hes_edge_input_seen' in symbols and '_hes_edge_input_until' in symbols
    assert b'MARK DAILY EDGE %u %u %u' in kernel.read_bytes()
    assert b'MARK EDGE CPU ms=%u ws=%u/%u client=%u/%u' in kernel.read_bytes()
    assert '_cpu_number' in subprocess.check_output(['nm','-u',work/'display/IcelandLegacyDisplayProbe.o'],text=True).split()
    print('HES Edge scheduler, interactive deadline and capacity telemetry linked')
metal='gpu-metal=1' in args
hwsched=os.getenv('HES_HWSCHED_PROBE')=='1'
burst=os.getenv('HES_HWSCHED_BURST')=='1'
render=os.getenv('HES_HWSCHED_RENDER')=='1'
assert int(burst)+int(render)<=int(hwsched)
assert [a for a in args if a.partition('=')[0]=='hes-hwsched']==([f'hes-hwsched={2 if render else 1}'] if hwsched else [])
if render:
    cargo = shutil.which('cargo') or str(Path.home()/'.cargo/bin/cargo')
    with tempfile.TemporaryDirectory() as target:
        tests = subprocess.run([cargo, 'test', '--locked', '--offline', '-p', 'native-metal-v2-ffi',
            '--features', 'hes-a840-only,host-mock', '--lib', '--', '--exact', 'tests::pipeline_key_render_and_compute',
            'tests::committed_plans_are_pooled_and_reused_by_the_next_command_buffer'], cwd=root/'NativeMetal', env=dict(os.environ, CARGO_TARGET_DIR=target),
            capture_output=True, text=True)
        assert tests.returncode == 0 and '2 passed;' in tests.stdout, tests.stderr[-1200:] + tests.stdout[-1200:]
        print('A840 pipeline keys and open-pass commit recovery verified',flush=True)
if hwsched:
    assert desktop and metal and page_size==4096
    def check_hwsched(image):
        assert (b'MARK HWS BURST n=' in image)==burst
        if render:
            for marker in (b'MARK GMU globals mapped=',b'MARK GMU bad code=',b'GMU BAD %u K %u',
                           b'MARK GMU ib1 f=',b'fsr=%x sop=%u',b'MARK GMU pipe=',b'MARK GMU ops f=',b'MARK GMU seq f=',b'MARK GMU rect f='):
                assert marker in image,marker
        for marker in (b'MARK GMU render adopted',b'MARK GMU vm probe ok',b'MARK GMU private VM write verified',b'GMU VM %s RC %X DETAIL %X',b'MARK GMU issue f=',b'MARK GMU job f=',b'MARK GMU stop stage='):
            assert (marker in image)==render,marker
        for marker in (b'hes-hwsched\0',b'MARK HWS FW core=',b'MARK HWS step=',b'MARK HWS MEM ',b'MARK HWS JOB ',b'MARK CSW phase=',b'MARK CSW trusted window verified'):
            assert marker in image,marker
    check_hwsched(kernel.read_bytes())
    if render:
        # Check the linked code, including the local VM callback and the
        # joint EP0 log path. Standalone D243 uses different XDCI classes.
        text=sorted((int(x[0],16),x[2]) for row in symbols.splitlines()
                    if len(x:=row.split())==3 and x[1] in ('s','S'))
        addresses={name:pc for pc,name in text}
        def calls(fragment,target,minimum=1):
            count=0
            dest=addresses[target]
            for (pc,name),(end,_) in zip(text,text[1:]):
                if fragment not in name or not 0<end-pc<=65536:
                    continue
                for i,(word,) in enumerate(struct.iter_unpack('<I',native.read(pc,(end-pc)&~3))):
                    if word>>26 not in (5,37):
                        continue
                    offset=((word&0x3ffffff)^0x2000000)-0x2000000
                    if pc+4*(i+offset)==dest:
                        count+=1
                        if count>=minimum:return True
            return False
        assert calls('NativeAdrenoRing11submitWords','_hesGmuSubmit')
        hwcg=os.getenv('HES_ASYNC_GMU')=='1' and os.getenv('HES_BALDUR_DESKTOP')=='1' and os.getenv('HES_DAILY')=='1' and os.getenv('HES_ALB_DAILY')=='1'
        assert (b'MARK HWS HWCG %u' in kernel.read_bytes())==hwcg
        if hwcg:
            clock_fn,=[s for s in addresses if 'hesEnableHwcg' in s]
            assert calls('gpuThread',clock_fn)
            print('HES A840 boot-only clock gating linked after HWSCHED adoption')
        if os.getenv('HES_ASYNC_GMU')=='1':
            assert calls('NativeAdrenoRing11submitWords','_hesGmuPending')
            assert calls('NativeAdrenoRing4wait','_hesGmuProgress')
            assert calls('NativeAdrenoSubmit6submit','_hesGmuPlanAsync',2)
            assert calls('hesCompletionCall','_hesGmuProgress')
            assert calls('_hesGmuSubmit','_hesGmuArm') and calls('_hesGmuProgress','_hesGmuWake')
            if (os.getenv('HES_EDGE_INPUT')=='1' and os.getenv('HES_GPU_PIPELINE','1')=='1'
                    and os.getenv('HES_GMU_YIELD')!='1' and os.getenv('HES_BALDUR_DVFS')!='1'):
                assert b'MARK GMU PIPE f=%u ws=%u/%u client=%u/%u' in kernel.read_bytes()
                assert b'MARK GMU PATH %x %x %x %x %x %x %x %x' in kernel.read_bytes()
                assert '_hesImportScope' in symbols
                assert b'MARK DPU TAIL direct' in kernel.read_bytes()
                assert calls('NativeAdrenoSubmit6submit','_hesGmuPlanFollow')
                assert calls('NativeAdrenoSubmit6submit','_hesGmuPrior')
                assert calls('_hesGmuProgress','_hesGmuArm')
                print('HES three-deep HWSCHED pipeline, ordered fence handoff and scanout tail linked')
            cooperative=os.getenv('HES_GMU_YIELD')=='1'
            assert ('_hes_gmu_yield_locked' in addresses)==cooperative
            single_poll=not cooperative and os.getenv('HES_BALDUR_DESKTOP')=='1' and os.getenv('HES_DAILY')=='1'
            for symbol in ('_hesGmuMessageIrq','_hesGmuMessageState'):
                assert (symbol in addresses)==single_poll,symbol
            if single_poll:
                assert all(name in addresses for name in ('_armcpu_spi_attach','_armcpu_spi_claim','_armcpu_spi_mask'))
                assert any('HesValidatedI' in name and '5resetEv' in name for name in addresses)
                assert not any('obs3AuditComplete' in name for name in addresses)
                assert '_hes_hfi_stats' in addresses
                assert b'MARK GPU CLIENT refused=' in kernel.read_bytes()
                assert b'gpu-mailbox\0' not in kernel.read_bytes()
                assert calls('HesHfiIrq9interrupt','_thread_wakeup_prim')
                print('HES HFI direct wake, bounded wait, scoped retirement and 64-slot validation linked')
            if cooperative:
                assert any(calls(name,'_hes_gmu_yield_locked') for name in ('runCore','fencePending'))
                assert calls('_hes_gmu_yield_locked','_hesGmuPending')
                assert calls('_hes_gmu_yield_locked','_IOLockSleepDeadline')
                assert b'MARK DPU YIELD ' in kernel.read_bytes()
                print('HES deferred WindowServer wait, pending recheck and bounded sleep linked')
            assert all(marker in kernel.read_bytes() for marker in
                       (b'MARK GMU ASYNC READY',b'MARK GMU ASYNC FIRST',
                        b'MARK GMU ASYNC SWITCH DONE',b'MARK DPU ASYNC '))
            print('HES ASYNC compositor issue, worker, retirement and wait hooks linked')
            if os.getenv('HES_GUARDED_SCANOUT')=='1':
                assert calls('_hes_scanout_claim','_hesGmuProgress')
                assert calls('_hes_dpu_borrow','_hes_scanout_no_writer')
                assert calls('_hes_scanout_no_writer','_hesGmuPending')
                assert not calls('_hes_scanout_no_writer','_hesGmuProgress')
                assert any(target in addresses and calls('_hes_scanout_claim',target)
                           for target in ('_lck_mtx_lock','_IOLockLock'))
                assert b'REJOIN\0' in kernel.read_bytes()
                print('HES protected format re-entry and serialized producer recheck linked')
        else:
            assert '_hesGmuPlanAsync' not in addresses
        assert calls('NativeAdrenoGpuContext8createVm','_hesGmuMapGlobals')
        assert calls('native_adreno_publish','_hesGmuSwitch')
        assert calls('SetupSession243','_hes_take')
        assert any('EarlyUsb243' in n and 'jointStart' in n for n in addresses)
        if os.getenv('HES_NO_PIXEL_PROBES')=='1' or '_hes_black_frame' not in symbols:
            assert not {'_hes_black_frame','_hes_compare_half','_hes_scanout_sample','_hes_offline_frames'}.intersection(symbols.split())
            assert not any(m in kernel.read_bytes() for m in (b'MARK PIX %u',b'MARK BOX %u',b'MARK TRIO %u',b'MARK SCAN %u',b'MARK GOP copy='))
            assert '_hesSurfaceHistory' in symbols and b'MARK HOLD %u' in kernel.read_bytes()
            assert '_hes_panic_bgra' in subprocess.check_output(['xcrun','nm','-u',work/'display/HesDpu.o'],text=True).split()
            print('No pixel probes, surface synchronization and panic scanout verified')
        else:
            assert calls('_hes_black_frame','_hesGmuStopText')
            assert calls('_hes_black_frame','_hesGmuSequence')
            assert calls('_hes_black_frame','_hesGmuDetail')
            assert calls('_hes_black_frame','_hesGmuRetiredFence')
        assert b'MARK AXI p=' in kernel.read_bytes()
        assert b'MARK GMU fetch pipe=' in kernel.read_bytes() and b'MARK GMU bridge=' in kernel.read_bytes()
        assert b'MARK GMU edge f=' in kernel.read_bytes()
        assert b'MARK GMU late n=' in kernel.read_bytes()
        assert calls('_hesDisplayReadback','_hesGmuLate')
        assert calls('NativeLegacyDisplay','_hesDisplayReadback',3)  # opaque method names
        assert calls('NativeAdrenoSubmit','_hesGmuSaveSequence')
        for method in ('7programEv','9writeWptrEj','14submitUnfencedEPKjm'):
            body=native.read(addresses['__ZN16NativeAdrenoRing'+method],16)
            # BTI, return kIOReturnUnsupported (0xe00002c7), RET.
            assert body==struct.pack('<4I',0xd503245f,0x528058e0,0x72bc0000,0xd65f03c0),method
        print('Linked GMU submit, privileged VM maps, fault markers, VM callback, disabled AP ring and joint USB event reader verified',flush=True)
        print('GMU HWSCHED render, single-job gate and process VM probe before Metal',flush=True)
    else:
        print('GMU HWSCHED', '96-job' if burst else 'single-job', 'probe only. Stops before desktop rendering.',flush=True)
align_dyld=os.getenv('HES_DYLD_ALIGN16K')=='1'
assert [a for a in args if a.partition('=')[0]=='dyld-align16k']==(['dyld-align16k=1'] if align_dyld else [])
if align_dyld:
    assert metal and page_size==4096 and b'dyld-align16k\0' in kernel.read_bytes()
    print('4K Metal dyld image alignment option present in kernel and arguments',flush=True)
if metal:
    assert desktop and page_size==4096 and not any(x.startswith('data-persist=') for x in args)
if desktop:
    # The GMU reads SMMU ID2 via a C callback from C++. Check the linked
    # arm64e instructions, since both objects also link with mismatched ABIs.
    def code_at(name,length):
        m=re.search(r'(?m)^([0-9a-f]+) S '+re.escape(name)+r'$',symbols)
        assert m,name
        return native.read(int(m[1],16),length)
    binder=code_at('_ArmSmmu4KBindMmio',0xc8)
    gmu=code_at('__ZN22NativeAdrenoGmuContext7bringUpEPK11ArmSmmu4KIojjjtPFvjEP28NativeAdrenoGmuContextReport',0x100)
    # mov x17,#0x392e followed by pacia x16,x17 / blraa x8,x17.
    assert binder.count(struct.pack('<II',0xd28725d1,0xdac10230))==2,'SMMU read callback PAC mismatch'
    assert struct.pack('<II',0xd28725d1,0xd73f0911) in gmu,'GMU read callback PAC mismatch'
    print('SMMU read callbacks and GMU caller agree on arm64e discriminator 0x392e',flush=True)
    handoff=hes_iceland_display.HANDOFF if hes_iceland_display.requested() else ('gpu-bundle-system=1',)
    profile=('hes-gpu=11','gpu-addon=1','gpu-metal=1',*handoff) if metal else ('hes-gpu=10','data-persist=2')
    c4=os.getenv('HES_C4')=='1'
    if c4:
        assert os.getenv('HES_IDLE_POWER')=='1' and 'armcpu-edge=1' in args
        assert 'armcpu-spi-cpu=0' in args and not any(a.startswith(('armcpu-spi-ipi=','armcpu-psci-idle=','platform-sleep=')) for a in args)
        assert b'MARK C4 ms=' in kernel.read_bytes()
    for flag in (*profile,*(() if c4 else ('armcpu-spi-ipi=1',)),'armcpu-self-ipi=1'):
        assert [a for a in args if a.partition('=')[0]==flag.partition('=')[0]]==[flag],flag
    assert not any(a.partition('=')[0]=='data-reset' for a in args)
    if os.getenv('HES_UFS_WIDE')=='1' and os.getenv('HES_QUIET_BOOT')=='1':
        import hes_hygiene
        hes_hygiene.verify(args,None,os.getenv('HES_EDGE_INPUT')=='1',hes_hygiene.tracing())
        assert [a for a in args if a.partition('=')[0]=='timebase-user']==['timebase-user=1']
        assert [a for a in args if a.partition('=')[0]=='boot-payload-release']==['boot-payload-release=1']
        assert all(n in symbols for n in ('_ml_timebase_user_scaled','_native_gpu_addon_released'))
        assert all(n in symbols for n in ('_hes_preempt_first','_hes_preempt_slow'))
        assert b'hes-preempt-trace\0' in kernel.read_bytes()
        if os.getenv('HES_APP_BASELINE')=='1':
            assert b'MARK VPS %u free=%u a=%u i=%u ext=%u/%u' in kernel.read_bytes()
            print('Pageout starvation snapshot format linked',flush=True)
        assert not any(a.partition('=')[0] in ('interrupt-masked-debug-mode','sched_preemption_disable_debug_mode','wdt') for a in args)
        assert all(n in symbols for n in ('_hes_irq_peak','_hes_irq_slow'))
        if os.getenv('HES_DAILY')=='1':
            assert all(n in symbols for n in ('_hes_daily_guard','_hes_irq_handlers'))
            assert b'hes-daily-guard\0' in kernel.read_bytes()
        assert b'hes-irq-trace\0' in kernel.read_bytes()
        subprocess.run([shim_python,'-B',root/'hes/scripts/test-hes-irq.py',kernel],check=True)
        print('Desktop IRQ/preemption timing: '+('diagnostic hooks enabled' if hes_hygiene.tracing()
              else 'daily guards enabled, optional PMC sampling off'),flush=True)
    if metal:
        assert not any(a.partition('=')[0]=='data-persist' for a in args)
        assert b'HES writable RAM Data ready' in kernel.read_bytes()
    store_probe=os.getenv('HES_STORE_PROBE')=='1'
    assert (b'MARK STORE RO status=' in kernel.read_bytes())==store_probe
    if store_probe:
        assert os.getenv('HES_PERSONA_DIAG')=='1' and metal
        assert 'hesProbeOnce' in symbols and '_native_ufs_store_mode' in symbols
        if 'ram_device.inc' in (work/'display/NativeRamBlock.cpp').read_text():
            for name in ('_hes_upl_4k', 'seedImportSparseI11HesRamPages', '11HesRamPages5write',
                         '14NativeRamBlock7doUnmap', '14NativeRamBlock11reportPages'):
                assert name in symbols, name
            assert b'MARK RAM4K n=%u trim=%u zero=%u upl=%u/%u' in kernel.read_bytes()
            if os.getenv('HES_APP_BASELINE')=='1':
                image_bytes=kernel.read_bytes()
                for mark in (b'MARK UPLMEM n=',b'MARK VM4K ms=',b'MARK WSFAULT pid=',
                             b'HES FAULT esr=',b'MARK GUI exec ms=',b'MARK GUI wall_exit ms=',
                             b'MARK GUI gpu ms=',b'MARK WRITE ms='):
                    assert mark in image_bytes,mark
                del image_bytes
                print('UPL failure handling, VM, WS exception and GUI timing markers linked')
            print('Temporary Data batch import, writes, unmap and UPL accounting linked')
        if 'hes_persona_snapshot' in (work/'hes/display/joint.inc').read_text():
            assert '_hes_persona_snapshot' in symbols.split()
            print('HES persona snapshot counters linked')
        assert '#define HES_STORE_PROBE 1' in (work/'display/HesProbe.cpp').read_text()
        data_enabled=os.getenv('HES_UFS_DATA')=='1'
        root_stage=os.getenv('HES_ROOT_STAGE')=='1'
        assert ('_hesRootAcquire' in symbols.split())==root_stage
        assert ('_hesRootClient' in symbols.split())==root_stage
        if root_stage:
            assert not data_enabled and '_hesDataPrepare' not in symbols
            root_kernel=kernel.read_bytes()
            assert b'MARK ROOT READ n=' in root_kernel and b'MARK ROOT DMA ' in root_kernel
            del root_kernel
            assert 'RootRead6encode' in symbols
            assert '#define HES_ROOT_STAGE 1' in (work/'display/HesProbe.cpp').read_text()
            for hook in ('_AccelerateCrypto_SHA256_compress','_ccsha256_ltc_di','_ccdigest_init','_ccdigest_update'):
                assert hook in symbols.split(),hook
            for label in (b'MARK ROOT HASH 4K ARM',b'MARK ROOT HASH 16K ARM',b'MARK ROOT HASH 4K REF',b'MARK ROOT HASH 16K REF'):
                assert label in kernel.read_bytes(),label
            print('HES volatile Data, verified root 1 MiB read-only DMA arena linked')
            print('HES XNU ARM64 page SHA-256, table and page reference checks linked')
        assert [a for a in args if a.partition('=')[0]=='hes-data']==(['hes-data=2'] if data_enabled else [])
        assert not any(a.partition('=')[0] in ('data-reset','native-ufs-root-writes') for a in args)
        assert (b'MARK DATA MODE result=' in kernel.read_bytes())==data_enabled
        if data_enabled:
            assert all(os.getenv(k)=='1' for k in ('HES_EXTERNAL_SEED','HES_REUSE_M6','HES_UFS_MCQ',
                                                    'HES_UFS_WIDE','HES_BALDUR_DESKTOP','HES_GENERIC_DMA'))
            assert '#define HES_UFS_DATA 1' in (work/'display/HesProbe.cpp').read_text()
            for mark in (b'MARK DATA CHECK pages=', b'MARK DATA ACTIVE direct=', b'MARK DATA IO ok=',
                         b'hes-data\0'):
                assert mark in kernel.read_bytes(),mark
            for fn in ('_hesDataPrepare','_hesDataStage','_native_ufs_store_mode','_native_ufs_store_open',
                       '_native_ufs_store_read','_native_ufs_store_readv','_native_ufs_store_write',
                       '_native_ufs_store_write_cached','_native_ufs_store_sync'):
                assert fn in symbols.split() and code_at(fn,12)!=struct.pack('<3I',0xd503245f,0x52800000,0xd65f03c0),fn
            assert 'DataCommand6encode' in symbols
            print('HES Data MCQ read, write, FUA, flush and zero-window admission linked, root read-only')
        else:
            # Verify the final linked arm64e code, not only the compile flags.
            # BTI C, mov w0,#0, ret. No call to a backend is reachable.
            for name in ('write','write_cached','sync'):
                assert code_at('_native_ufs_store_'+name,12)==struct.pack('<3I',0xd503245f,0x52800000,0xd65f03c0)
            mode=struct.unpack('<7I',code_at('_native_ufs_store_mode',28))
            assert mode[3]>>26==0x25 and mode[4:]==(0x52800000,0xa8c17bfd,0xd65f0fff)
            print('Read-only HES header probe linked, mode zero, writes and sync return failure')
    for fn in ('_hesStoreIssue','_hes_adreno840_probe')+(() if store_probe else ('_native_ufs_store_write',)):
        match=re.search(r'(?m)^([0-9a-f]+) S '+fn+r'$',symbols)
        assert match,fn
        assert 0xd65f03c0 not in struct.unpack('<4I',native.read(int(match[1],16),16)),fn
    print('SMP arguments and GPU/UFS entry points verified',flush=True)
    bootname='HES-E9-4K-OD-EDGE-boot_a.img' if edge else 'HES-E9-4K-OD-SMP-boot_a.img'
if metal:
    bootname=bootname.replace('-boot_a.img','-Metal-boot_a.img')
if hwsched:
    bootname=bootname.replace('-Metal-', '-HWSCHED-Render-' if render else '-HWSCHED-96-' if burst else '-HWSCHED-Probe-')
if page_size==16384:
    bootname=bootname.replace('-4K-', '-16K-TEST-')
imgs={
 bootname:(out/'hes-w00-d121-debug-v4.img',(out/'SHA256SUMS').read_text().split()[0]),
 'HES-original-boot_a.img':(root/'private/boot-input/boot_a.img','565f1e43e9f817e3bb07a5c7629ba286c021d658ed8cdb2535ddc464c01c98b2')}
for name,(p,h) in imgs.items():
    assert digest(p)==h,name
    if not (release/name).exists():
        # Do not follow a link or share a writable inode with the rollback file.
        with p.open('rb') as src,(release/name).open('xb') as dst:
            shutil.copyfileobj(src,dst,1<<20)
    assert not (release/name).is_symlink() and not p.samefile(release/name)
    assert digest(release/name)==h
stock=(release/'HES-original-boot_a.img').read_bytes()
assert len(stock)==96*1024**2 and stock[:8]==b'ANDROID!'
del stock
img=(release/bootname).read_bytes()
image_length=hes_lzma.image_bytes(os.getenv('HES_DAILY')=='1')
assert len(img)==image_length+4096 and img[:8]==b'ANDROID!'
assert struct.unpack_from('<4I',img,8)==(image_length,0,0,1584)
assert struct.unpack_from('<Q',img,4112)==(image_length,)
assert struct.unpack_from('<I',img,40)==(4,) and img[1580:1584]==bytes(4)
assert img[4096:8192]==(out/'shim.bin').read_bytes()
assert img[8192:0x102000]==(out/'fd.prefix').read_bytes()
with tempfile.TemporaryDirectory() as td:
    t=Path(td)
    packed=t/'packed'
    packed.write_bytes(img[0x102000:])
    fat=t/'decoded.img'
    hes_lzma.decode(packed,fat)
    assert digest(fat)==digest(out/'decoded.img')
    def get(n):return subprocess.check_output(['mtype','-i',str(fat),'::EFI/UniXNU/'+n])
    cfg=tomllib.loads(get('unixnu.toml').decode())
    entry,=[x for x in cfg['entry'] if x['id']==cfg['boot']['default']]
    assert entry['type']=='xnu' and entry['path']=='Payloads/kernel.macho'
    if os.getenv('HES_BOOT_MENU')=='1':
        assert os.getenv('HES_DAILY')=='1' and cfg['boot']['timeout']==3
        assert entry['id']=='xnu' and entry['title']=='macOS 27.3 (HES-W00)'
        assert entry['args'].split().count('-v')==1
    assert entry['args'].split()==tomllib.loads((work/'hes/board.toml').read_text())['payload']['kernel_args']
    assert b'D121  E9' in get(entry['path'])
    assert get(entry['path'])==(work/'kernel.macho').read_bytes()
    seed=Path('private/hes16/data-hes-usb.dbr' if os.getenv('HES_USB_SSH')=='1' else 'private/hes16/data-hes-bootjobs28.dbr' if os.getenv('HES_APP_BASELINE')=='1' else 'private/hes16/data-hes-bootjobs.dbr' if os.getenv('HES_BOOTJOBS')=='1' else 'private/hes16/data-hes-quiet.dbr' if os.getenv('HES_DOCK_VISIBLE')=='1' else 'private/hes16/data-hes-awake.dbr' if os.getenv('HES_DESKTOP_AWAKE')=='1' else 'private/hes16/data-hes-login.dbr' if os.getenv('HES_AUTO_LOGIN')=='1' else 'private/hes16/data-od.dbr')
    if os.getenv('HES_QUIET_SYMBOLS')=='1':
        assert seed.name=='data-hes-bootjobs28.dbr' and page_size==4096 and os.getenv('HES_OFFLINE_OD')=='1'
        assert os.getenv('HES_STORE_PROBE')=='1' and os.getenv('HES_PERSONA_DIAG')=='1'
        assert not any(x.startswith(('data-persist','native-ufs-root-writes')) for x in entry['args'].split())
        import hes_symbol_seed
        hes_symbol_seed.prepare(verify_only=True)
        seed=seed.with_name('data-hes-symbol29.dbr')
    if os.getenv('HES_LARGE_UI')=='1':
        assert seed.name=='data-hes-symbol29.dbr' and os.getenv('HES_MEDIUM_SCALE')!='1'
        assert os.getenv('HES_DESKTOP_SCALE')==('2' if os.getenv('HES_HIDPI')=='1' or os.getenv('HES_DISPLAY_RECOVERY')=='1' else '3')
        import hes_large_seed
        hes_large_seed.prepare(verify_only=True)
        seed=seed.with_name('data-hes-large.dbr')
    if os.getenv('HES_NATIVE_UI')=='1':
        assert seed.name=='data-hes-large.dbr'
        seed=seed.with_name('data-hes-native-ui-v2.dbr')
    if os.getenv('HES_ZH_HANS')=='1':
        assert seed.name=='data-hes-native-ui-v2.dbr'
        seed=seed.with_name('data-hes-zh-hans-v2.dbr')
    if os.getenv('HES_DISPLAY_RECOVERY')=='1':
        assert seed.name=='data-hes-zh-hans-v2.dbr' and (os.getenv('HES_HD224_120')=='1')==(os.getenv('HES_TABLET_UI')=='1')
        seed=seed.with_name('data-hes-display-recovery-v2.dbr')
        generated=(work/'display/NativeLegacyDisplay.cpp').read_text()
        assert 'FullFrameRequired' not in generated
        land=os.getenv('HES_LANDSCAPE')=='1'
        for key,val in [('IOMFBDisableFlip','True'),('SupportsRotation','False'),('IOMFBSupportsRotation','False')]:
            assert generated.count(f'setProperty("{key}",kOSBoolean{val})')==int(land)
            assert generated.count(f'"{key}"')==int(land)
        assert 'putNumber(scaling,"RGBLayer_MaxScale",4)' in generated
        assert 'edid[8]=0x55;edid[9]=0xd8;' in generated and 'edid[10]=0x01;' in generated
        if os.getenv('HES_TABLET_UI')!='1':
            assert b'RATECHECK' not in kernel.read_bytes() and 'hes_hd224_rate' not in generated
        print('Verified original scaler and EDID 55d8/1')
    if os.getenv('HES_RETINA_TRIAL')=='1':
        assert seed.name=='data-hes-display-recovery-v2.dbr'
        seed=seed.with_name('data-hes-retina-trial.dbr')
        if os.getenv('HES_TABLET_UI')!='1':
            print('Verified opt-in native 2x trial seed with separate rollback process')
    if os.getenv('HES_TABLET_UI')=='1':
        assert seed.name=='data-hes-display-recovery-v2.dbr' and os.getenv('HES_DPU')=='1'
        seed=seed.with_name('data-hes-tablet-manual.dbr')
        if os.getenv('HES_READ_METER')=='1':
            assert os.getenv('HES_STAGE_TOUCH')=='1'
            assert re.search(r'(?m)^[0-9a-f]+ S _hesReadMeter$',symbols)
            assert all(tag in kernel.read_bytes() for tag in (b'HESReadMeter', b'MARK UFSMETER t='))
            seed=seed.with_name('data-hes-tablet-read-v1.dbr')
            if os.getenv('HES_DAILY')=='1':
                import hes_daily
                seed=hes_daily.work()/'data-hes-daily.dbr'
                if os.getenv('HES_EXTERNAL_SEED')=='1':
                    seed=seed.with_name('external.dbr')
                    assert '_hesReadExternal' in symbols and b'MARK EXT seed verified' in kernel.read_bytes()
                render_version='10' if os.getenv('HES_ALB_DAILY')=='1' else '8'
                if os.getenv('HES_A840_GMEM')=='1':
                    assert render_version=='10'
                    render_version='12' if os.getenv('HES_QUARTZ_AIR')=='1' else '11'
                if os.getenv('HES_BALDUR_DESKTOP')=='1':
                    assert render_version=='12'
                    render_version=desktop_version(os.environ)
                    battery_wire=runpy.run_path(str(root/'hes/daily/battery.py'))['verify_qbg']()
                    image_bytes=kernel.read_bytes()
                    assert b'MARK DAILY QBG ' in image_bytes and b'MARK DAILY QSYNC ' in image_bytes
                    assert all(image_bytes.count(packet)==1 for packet in battery_wire)
                    del image_bytes
                    print('HES .117 primary battery model and QBG configuration match the tablet DT')
                assert os.getenv('HES_RENDER_VERSION')==render_version and 'hes-ca-wake=' not in entry['args']
                for sym in ('_hes_te_start','_hes_ca_wake_rate','_hes_async_window'):
                    assert sym not in symbols,sym
                assert '_hes_wake_touch' not in symbols and b'MARK THP WAKE' not in kernel.read_bytes()
                for sym in ('_hes_daily_tick','_hes_daily_stop','_hes_panel_dark','_hes_send_buttons'):
                    assert sym in symbols,sym
                assert b'MARK DAILY MANUALLIGHT 1 0 0' in kernel.read_bytes()
                assert all(name not in symbols.split() for name in (
                    '_hes_panel_auto_request','_hes_als_nits','_sheng_als_hid_allocate','_sheng_backlight_set_als',
                    '_sheng_als_attach','_sheng_als_notify_display','_native_als_stats'))
                imu=os.getenv('HES_REUSE_M6')=='1' and os.getenv('HES_BALDUR_DESKTOP')=='1'
                for symbol in ('_sheng_fastrpc_start','_sheng_tftp_attach','_native_fastrpc_stats',
                               '_hes_motion_attach','_hes_motion_offline','_hes_motion_interval',
                               '_hes_rgb_register','_hes_rgb_request','_hes_rgb_get',
                               '_hes_motion_hid','_hes_motion_tick','_hes_haptic_tick','_hes_haptic_hid',
                               '_hes_haptic_request'):
                    assert (symbol in symbols.split())==imu,symbol
                if imu:
                    contents=kernel.read_bytes()
                    for tag in (b'proc/device-tree/honor_sensor_info/product_name',
                                b'MARK DAILY IMUDROP ',b'hes-unit-serial',
                                b'MARK DAILY SENSOPEN ',b'MARK DAILY IMUEVENT ',b'MARK DAILY MOTION ',b'MARK DAILY SENSORPD ',b'HES_bmi3x0_0.json.bmi3x0_0_platform.orient',
                                b'HES BMI3x0 Accelerometer',b'HES BMI3x0 Gyroscope',b'HES Left Haptics',
                                b'HES Right Haptics',b'MARK DAILY HAPTIC '):
                        assert tag in contents,tag
                    rgb=runpy.run_path(str(root/'hes/daily/rgb.py'))
                    rgb['libraries']()
                    for marker in (b'HES_honor_rgb_light.json.honor_rgb_light.config',
                                   b'honor_rgb_light_platform.config',b'MARK DAILY RGB ',b'hesrgb\0'):
                        assert marker in contents,marker
                    print('HES six application lights, .117 registry and manual brightness verified')
                    haptic_ram=runpy.run_path(str(root/'hes/daily/haptics.py'))['board']
                    assert contents.count(haptic_ram())==1
                    print('HES SE22 dual haptics, verified RAM and separate manual HID outputs')
                    if os.getenv('HES_ROOT_STAGE')=='1':
                        runpy.run_path(str(root/'hes/daily/chassis.py'))['verify']()
                        for name in ('_hes_light_power','_hes_fan_tick','_hes_rgb_blank','_hes_rgb_power_status'):
                            assert name in symbols.split(),name
                        if os.getenv('HES_UI_MEMLAT')=='1':
                            assert '_hes_fan_thermal' in symbols.split()
                        assert b'HESFanSample' in contents and b'MARK DAILY FAN ' in contents
                        print('HES .117 light enable and fan power isolation, PWM, tach and thermal telemetry')
                        assert '#define HES_USB_DUAL_ROLE 1' in (work/'display/HesProbe.cpp').read_text()
                        assert '#define HES_USB_BULK 1' in (work/'display/HesProbe.cpp').read_text()
                        assert b'hesbulk\0' in contents and b'MARK DAILY USBPIPE ' in contents
                        assert b'MARK DAILY RTC ' in contents
                        for name in ('_hes_board_rtc','_hes_rtc_status','_hes_rtc_gauge_utc'):
                            assert name in symbols.split(),name
                        refs=subprocess.check_output(['nm','-u',work/'display/daily/HesRtc.o'],text=True).split()
                        assert '_hes_try_spmi' in refs and '_hes_leave_spmi' in refs
                        assert '_qcom_smem_read32' in refs and '_qcom_smem_partition' in refs
                        assert '_qcom_smem_write32' not in refs and '_qcom_smem_alloc' not in refs
                        print('HES PMK8850 read observer, SMEM time offset and conditional QBG clock linked')
                        assert b'HESConnectorInfo\0' in contents
                        for name in ('_hes_device_link','_hes_live_scanout','_hes_connector_tick','_hes_connector_publish'):
                            assert name in symbols.split(),name
                        for name in ('_hes_bulk_register','_hes_bulk_online','_hes_bulk_claim',
                                     '_hes_bulk_current','_hes_bulk_finish','_hes_bulk_wait'):
                            assert name in symbols.split(),name
                        for name in ('_hes_typec_state','_hes_usb_repeater','_hes_usb_dpdm',
                                     '_hes_usb_repeater_host','_hes_usb_qmp_table','_hes_host_report',
                                     '_hes_host_ready','_hes_host_start','_hes_host_observe','_hes_host_stop'):
                            assert name in symbols.split(),name
                        for tag in (b'MARK DAILY TYPEC ',b'MARK DAILY USBROLE ',b'MARK DAILY USBSPEED ',
                                    b'MARK DAILY USBHALT ',
                                    b'MARK DAILY XHCI ',b'MARK DAILY OTG ',b'HesDwc3Xhci',b'HesUsbHostNub',
                                    b'HesHostMapper',b'iommu-parent'):
                            assert tag in contents,tag
                        conf=runpy.run_path(str(root/'hes/usb/dual_role.py'))
                        pairs,host=conf['params'](root/'private/running.dtb')
                        assert (pairs,host)==conf['params'](root/'private/live.dtb')
                        raw=b''.join(a.to_bytes(2,'little')+b.to_bytes(2,'little') for a,b in pairs)
                        assert contents.count(raw)==1 and bytes(host) in contents
                        print('HES USB3/OTG, 32 KiB bidirectional bulk, .117 QMP and eUSB2 profiles, WCD, UCSI, AppleUSBXHCI linked')
                        dp_port=runpy.run_path(str(root/'hes/dp/build.py'))
                        for dt in ('live','running'):dp_port['hardware'](root/'private'/(dt+'.dtb'))
                        for name in ('_hes_dp_state','_hes_dp_aux_switch','_hes_dp_link_update','_hes_dp_link_end',
                                     '_hes_dp_scanout_ready','_hes_dp_scanout_busy','_hes_dp_scanout_signal',
                                     '_hes_dp_copy_edid','_hes_dp_select_mode','_hes_dp_link_history',
                                     '_hes_dp_timings','_iceland_dp_lit','_hes_dp_schedule',
                                     '_hes_dp_direct_flip','_hes_dp_report','_hes_external_start',
                                     '_hes_external_display_allocate','__ZTV18HesExternalDisplay',
                                     '__GLOBAL__sub_I_HesExternalDisplay.cpp','_iceland_dpout_register',
                                     '_iceland_dp_get_link','_iceland_dp_set_mode','_iceland_dp_stream',
                                     '_iceland_dpout_direct_map','_iceland_dpout_flushed'):
                            assert name in symbols.split(),name
                        for tag in (b'MARK DAILY DPALT ',b'MARK DAILY DPLINK ',b'MARK DAILY DPDPU ',
                                    b'MARK DAILY WCDPATH ',b'MARK DAILY DPTRACE ',b'MARK DAILY DPHIST ',b'MARK DAILY DPHEAD ',b'hes-dp-out',b'HesDisplayPort'):
                            assert tag in contents,tag
                        assert (work/'display/HesExternalDisplay.cpp').read_text()==dp_port['external_source']()
                        assert (work/'display/dp/HesDpLink.c').read_text()==dp_port['link_source']()
                        assert (work/'display/dp/HesMonitor.cpp').read_text()==dp_port['monitor_source']()
                        print('HES DP .117 Alt Mode, AUX, DPTX0, CTL1 DMA2/3, independent IOMFB head and history linked')
                    del contents
                    print('HES BMI3x0, separate ADSP motion streams and HID devices with client intervals')
                print('HES manual brightness only, no ALS stream or ambient HID')
                assert calls('gprCmd','_ar_answer_matches')
                assert calls('_sheng_audio_request','_thread_wakeup_prim')
                assert any(calls(name,'_clear_wait') for name in ('waitAudioUntil','serveAudio','nextAnswer','audioWorker'))
                print('HES AudioReach identity check, HAL wake and lost-wake recovery linked')
                for sym in ('_hes_daily_start','_hes_service_route','_hes_battery_start','_hes_backlight_start','_hes_audio_start','_sheng_audio_service_start','_sheng_audio_request',
                            '_iceland_wifi_probe','_iceland_bluetooth_probe','_iceland_adsp_start','_sheng_qrtr_start',
                            '_iceland_wifi_menu_uc_opened',
                            '_hes_join_state','_native_owner_addon_sbin_status','_qbt_transport_boot_result','_hes_bt_announce',
                            '_sysctl__kern_qbt_boot','_sysctl__kern_qbt_power_on',
                            '_sysctl__kern_monotonicclock','_sysctl__kern_monotonicclock_usecs',
                            '_sysctl__kern_monotonicclock_rate_usecs','_sysctl__kern_monotoniclock_offset_usecs'):
                    assert sym in symbols,sym
                assert all(re.search(r'(?m)^[0-9a-f]+ [Ss] _sysctl__kern_'+name+r'$',symbols)
                           for name in ('monotonicclock','monotonicclock_usecs','monotonicclock_rate_usecs',
                                        'monotoniclock_offset_usecs'))
                assert b'MARK SERVICE %x ' in kernel.read_bytes()
                assert b'MARK APPERR %x ' in kernel.read_bytes()
                probe_refs=subprocess.check_output(
                    ['nm','-u',work/'display/IcelandLegacyDisplayProbe.o'],text=True).split()
                for name in ('_hes_launch_snapshot','_hes_health_snapshot'):
                    assert name in symbols.split() and name in probe_refs,name
                if os.getenv('HES_REUSE_M6')=='1':
                    clock_symbols=subprocess.check_output(
                        ['nm',work/'display/daily/HesCoreTime.o'],text=True).split()
                    assert all(k in clock_symbols for k in ('_hes_calendar_register',
                        '_hes_calendar_read','_hes_calendar_set','_armdt_platform_clock_register'))
                    assert '_armdt_platform_clock_register' in symbols.split()
                assert b'MARK DAILY REFRESH ' in kernel.read_bytes()
                bt_kernel=kernel.read_bytes()
                assert b'MARK DAILY BTCLIENT ' in bt_kernel
                assert '_hes_bt_tty_stats' in symbols and '_hes_bt_services' in symbols
                assert '_hes_bt_frame_stats' in symbols and b'MARK DAILY BTRX ' in bt_kernel
                print('HES Hamilton H4 admission, LE reserve and event counts linked')
                assert b'BTSVC' in kernel.read_bytes()
                if os.getenv('HES_REUSE_M6')=='1':
                    for path in (b'/private/var/ngpu/sbin\x00',b'/private/var/ngpu/lib\x00'):
                        assert path not in kernel.read_bytes(), 'unexpected M6 system directory overlay'
                    print('HES OS Bluetooth services selected, no M6 lib or sbin overlays')
                assert all(s in kernel.read_bytes() for s in
                           (b'MARK DAILY BTTTY ',b'MARK DAILY SHARED ',b'MARK DAILY FGCC '))
                assert entry['args'].split().count('memory-outside=0')==1
                import hes_handoff
                body=kernel.read_bytes()
                hes_handoff.check(entry['args'],body)
                if os.getenv('HES_REUSE_M6')=='1' and os.getenv('HES_FAST_PRESENT')=='1':
                    hes_handoff.check_physical_bluetooth(entry['args'],body)
                    assert b'HESBtHw\x00' in body and b'BTHW\x00' in body
                    assert '_native_vmm_hide_hits' in symbols.split()
                    assert '_hes_rgb_fan' in symbols.split()
                    print('HES physical Bluetooth hardware profile and unchanged swap retirement verified')
                assert (b'/private/var/firmware/kiwi/hes-join.bin' in body)==bool(hes_daily.personal())
                for frag in (b'MARK DAILY BAT ',b'PMIC_RTR_SOCCP_APPS',b'HESDisplay',b'MARK DAILY SOUND ',b'darwinboot-memory-outside-kept',b'hmtbtfw20.tlv',b'hmtnv20.b2e',
                             b'MARK DAILY FG ',b'HESBatteryMillivolts',b'MARK DAILY POWER ',b'HESPowerSample',b'hes_w00_bdwlan.elf',b'avs/audio',b'charger/charger'):
                    assert frag in body,frag
                for light in (b'stk6b9x_0_platform.config',b'HES_stk6b9x_0.json',b'MARK DAILY ALSSET '):
                    assert light not in body,light
                print('HES daily devices, Metal v'+render_version+' and HES desktop handoff verified')
            print('Manual read meter, bounded global UFS counters and guest desktop command verified')
        else:
            assert b'HESReadMeter' not in kernel.read_bytes()
        assert all(tag in kernel.read_bytes() for tag in (b'FIFOCFG', b'IDLEWAIT'))
        assert entry['args'].split().count('hes-fbmenu=1')==1
        assert b'/Users/hes/.hes-fastboot-once' not in kernel.read_bytes()
        assert b'/private/var/ngpu/bin/hes-fbmenu' in kernel.read_bytes()
        assert b'hes_menu_destination' in kernel.read_bytes()
        assert b'MARK TAP flip=' in kernel.read_bytes()
        print('Verified desktop Fastboot request, kernel switch and HID-to-flip timing')
        print('Verified default Dock, manual scaling only and HD224 FIFO diagnostics')
    if os.getenv('HES_HIDPI')=='1':
        assert seed.name=='data-hes-zh-hans-v2.dbr' and os.getenv('HES_DPU')=='1'
        seed=seed.with_name('data-hes-hidpi-zh-v2.dbr')
        generated=(work/'display/NativeLegacyDisplay.cpp').read_text()
        for key in ('FullFrameRequired','IOMFBDisableFlip','IOMFBSupportsRotation','YUVLayer_MaxScale'):
            assert key in generated and key.encode() in kernel.read_bytes()
        for layer in ('RGB','YUV'):
            for suffix in ('MinScaleFraction','MaxScale'):
                assert f'putNumber(scaling,"{layer}Layer_{suffix}",1)' in generated
        print('Verified HES full-frame 1:1 RGB/YUV limits and Chinese HiDPI seed')
    assert digest(seed)==seed.with_suffix('.sha256').read_text().strip()
    assert get(entry['initrd'])==(work/'root.img').read_bytes()==seed.read_bytes()
    adt=get(entry['path']+'.adt')
    if os.getenv('HES_DAILY')=='1':
        from hes_persona_adt import parse
        devices=parse(adt)
        assert devices['psci',]['method']==b'smc\0'
        assert b'HESPowerOffReady' in kernel.read_bytes() and b'HESRestartReady' in kernel.read_bytes()
        print('Verified HES PSCI SMC conduit and system transition properties')
        radio=devices['arm-io','bluetooth']
        assert radio['device_type']==b'bluetooth\0' and radio['transport-encoding']==struct.pack('<I',3)
        assert radio['transport-speed']==struct.pack('<I',3200000) and 'local-mac-address' not in radio
        assert ('arm-io','wlan') in devices
        print('HES ADT PCIe Wi-Fi, macOS UART (3) and H4 TTY operating rate verified')
    outline=os.getenv('HES_NO_ISLAND')=='1'
    if outline:
        assert os.getenv('HES_UNOCCLUDED')=='1' and not hes_iceland_display.requested()
    if os.getenv('HES_UNOCCLUDED')=='1':
        from hes_persona_adt import parse
        from hes_screen import check as check_screen
        menu_edges=outline and os.getenv('HES_DAILY')=='1'
        bgra=os.getenv('HES_BALDUR_BGRA')=='1'
        if os.getenv('HES_BALDUR_DESKTOP')=='1':
            # 44fd on wBHebw: never force a framebuffer format before the
            # renderer has negotiated a supported full-screen texture.
            assert not bgra and menu_edges and os.getenv('HES_RENDER_VERSION')==desktop_version(os.environ)
            assert os.getenv('HES_GUARDED_SCANOUT')=='1'
            assert 'hesBgraDirect' in generated and 'hesHalfDirect' in generated
            assert b'MARK DPU METAL8 ' in kernel.read_bytes()
        srgb=os.getenv('HES_BALDUR_SRGB')=='1'
        check_screen(parse(adt),outline=outline,menu_edges=menu_edges,bgra=bgra,srgb=srgb)
        if os.getenv('HES_DAILY')=='1' and os.getenv('HES_BALDUR_DESKTOP')=='1':
            import hes_identity
            print(hes_identity.verify(parse(adt),os.environ))
            assert all(b in kernel.read_bytes() for b in (b'hes-display-model',b'hes-unit-serial',b'product-soc-name'))
        if srgb:
            assert overlap and menu_edges and not bgra
            print('HES Baldur sRGB product strings, negotiated compositor surface format verified')
        if outline:
            assert b'text-fixups\0' in kernel.read_bytes()
            print('CoreUI 1986 outline, two exact 26C5035r entries in /chosen')
            if menu_edges: print('MenuBarAgent + AppKit outer bounds 31 pt, SkyLight menu height verified against the HES profile')
        print('HES /product/partially-occluded-display=0, original corners, scale and model verified')
    if os.getenv('HES_HIGH_RAM')=='1':
        from hes_high_ram import FLOOR, WINDOW, check_budget_args, check_geometry
        from hes_persona_adt import parse
        check_geometry(kernel)
        chosen=parse(adt)['chosen',]
        assert desktop and page_size==4096 and os.getenv('HES_STORE_PROBE')=='1'
        assert chosen['darwinboot-memory-size']==struct.pack('<Q',WINDOW)
        assert chosen['darwinboot-memory-floor']==struct.pack('<Q',FLOOR)
        assert chosen['darwinboot-memory-excluded']==bytes(64*16)
        assert chosen['darwinboot-loader-inputs']==bytes(64)
        daily=os.getenv('HES_DAILY')=='1'
        if daily:
            assert chosen['darwinboot-memory-outside']==bytes(64*16)
            assert chosen['darwinboot-memory-outside-kept']==struct.pack('<4Q',
                0xafd00000,0x70000,0xb0000000,0x8000000)
            assert [v for v in entry['args'].split() if v.startswith('memory-outside=')]==['memory-outside=0']
        else:
            assert 'darwinboot-memory-outside' not in chosen
            assert 'darwinboot-memory-outside-kept' not in chosen
        check_budget_args(entry['args'].split())
        assert b'vm_compression_limit\0' in kernel.read_bytes() and b'vm_max_num_swap_files\0' in kernel.read_bytes()
        assert b'MARK RAMWIN page=' in kernel.read_bytes()
        print(f'{WINDOW>>20} MiB high bank request, 64 exclusion slots,',
              'DSP and WLAN reserved, outside VM disabled' if daily else 'no outside ranges')
        print('4 GiB compressor pool ceiling and 1 GiB freezer address reserve, in-memory mode')
    if os.getenv('HES_PANEL_CADENCE')=='1':
        assert os.getenv('HES_HD224_120')==os.getenv('HES_TABLET_UI')=='1'
        assert b'MARK DPU CAD %x %x %x %x %x %x %x %x %x' in kernel.read_bytes()
        print('Passive INTF, TE and successful display latch counters linked')
    if os.getenv('HES_INTF_120')=='1':
        assert os.getenv('HES_FAST_PRESENT')==os.getenv('HES_HD224_120')=='1'
        assert all(key in kernel.read_bytes() for key in (b'AUTOCOUNT\0',b'AUTORESULT\0'))
        if os.getenv('HES_BALDUR_DESKTOP')=='1' and os.getenv('HES_DAILY')=='1' and os.getenv('HES_BALDUR_DVFS')!='1':
            image=kernel.read_bytes()
            dfps=os.getenv('HES_DFPS')=='1'
            if dfps:
                assert high_panel and b'IDLERATE\0' not in image
                assert all(tag in image for tag in (b'DFPSOK\0',b'DFPSBACK\0',b'DFPSREST\0'))
            else:
                assert b'IDLERATE\0' in image
            assert '_hesScanoutAudit' in symbols.split()
            assert '_hes_display_quiet' in symbols.split()
            assert all(tag in image for tag in (b'MARK GMU QUIET entered\0',b'MARK GMU QUIET left\0',
                                                b'MARK GMU QUIET denied\0'))
            del image
            print('HES idle 60 Hz panel DFPS, high rate restore and GPU alias audit linked' if dfps else
                  'HES idle 55 Hz transfer, 165 Hz resume with 60/120 fallback and GPU alias audit linked'
                  if high_panel else 'HES idle 60 Hz transfer, 120 Hz resume and per-surface GPU alias audit linked')
            print('HES verified idle display to GMU low vote and background sampling linked')
        print('HD224 guarded INTF1 refresh, paired frame counters and rollback linked')
    if os.getenv('HES_FAST_PRESENT')=='1':
        assert os.getenv('HES_CPU_SCANOUT')==os.getenv('HES_PANEL_CADENCE')=='1'
        assert os.getenv('HES_PANEL')!='1' and os.getenv('HES_NO_PIXEL_PROBES')=='1'
        generated=(work/'display/NativeLegacyDisplay.cpp').read_text()
        assert (root/'hes/display/HesFastRows.h').read_text() in generated
        if os.getenv('HES_BLANK_PACE')=='1':
            assert '_hes_panel_blanked' in symbols.split()
            assert '#define HES_BLANK_PACE 1' in generated
            assert 'if(offscreen && hesBlank.defer(traceId(request),hesBlankMs()))return;' in generated
            assert 'if(d->hesBlank.tick(hidden,hesBlankMs()))d->kickSwapQueue();' in generated
            print('HES confirmed blank pacing and key-timer restart linked')
        timer=(root/'hes/display/HesFlipTimer.inc').read_text()
        if os.getenv('HES_DAILY')=='1':
            assert generated.count('hesStartDaily(loop);')==1
            assert generated.count('d->hesStopDaily();')==1
            timer=(root/'hes/display/HesDailyTimer.inc').read_text()+timer
            timer=timer.replace('        hesFlipTimer=timer;','        hesFlipTimer=timer;\n        hesStartDaily(loop);')
            timer=timer.replace('            d->hesCancelFlip();','            d->hesStopDaily();\n            d->hesCancelFlip();')
            if os.getenv('HES_BALDUR_DESKTOP')=='1':
                timer=timer.replace('!isValidated(request) || request!=pendingSwapRequest() || traceId(request)!=job.seq',
                                    '!job.seq || request!=pendingSwapRequest() || traceId(request)!=job.seq')
        assert timer in generated
        assert 'hesTiming,scan && fullLinear)' in generated
        assert 'hesSubmission={request,scan,traceId(request)' in generated
        assert 'hesStartFlipTimer(loop);' in generated and 'hesStopFlipTimer();' in generated
        assert 'bool are_timings_enabled() override { return false; }' in generated
        cancel=generated.split('void clear_up_swap_queue_gated() override {',1)[1].split('\n    }',1)[0]
        assert cancel.count('hesCancelFlip();')==1 and 'MARK DPU CANCEL ' in cancel
        assert cancel.index('hesCancelFlip();')<cancel.index('hesPending={};')<cancel.index(
            'IOMobileFramebufferLegacy::clear_up_swap_queue_gated();')
        assert b'MARK DPU PRESENT %u ok=%u us=%llu polls=%u yield_us=%llu' in kernel.read_bytes()
        print('Gated post-flush presentation timer linked')
    if os.getenv('HES_EDGE_PRESENT')=='1':
        assert os.getenv('HES_FAST_PRESENT')==os.getenv('HES_INTF_120')=='1'
        assert os.getenv('HES_HID_SLOT_IDS')==os.getenv('HES_BALANCED_DVFS')=='1'
        assert (root/'hes/display/HesFrameCost.h').read_text() in generated
        assert all(key in kernel.read_bytes() for key in
                   (b'MARK DPU PIPE ',b'MARK DPU COST ',b'HOLD_FAIL\0'))
        print('HD224 paired-counter overlap, front buffer quarantine and phase timing linked')
    if os.getenv('HES_REGION_SYNC')=='1':
        assert os.getenv('HES_EDGE_PRESENT')=='1'
        assert generated.index('cost.point(3);') < generated.index('hes_sync_fp16(source->') < generated.index('cost.point(4);')
        assert 'if(!regionSync){\n            flush_dcache64(' in generated
        assert 'unsigned(regionSync)<<3' in generated
        assert generated.index('cost.point(4);') < generated.index('if(scan && regionSync && !hesStable(true))') < \
            generated.index('convertHalfRows(hesTarget') < generated.index('if(!hesStable())return;',generated.index('convertHalfRows(hesTarget'))
        assert b'MARK DPU PRECHECK ' in kernel.read_bytes()
        sync_refs=subprocess.check_output(['xcrun','nm','-u',work/'display/HesFrameSync.o'],text=True).split()
        required={'_FlushPoC_DcacheRegion','_current_thread','_PAGE_SHIFT_CONST'}
        if os.getenv('HES_SYNC_PAIR')=='1':
            required.update(('_thread_call_allocate_with_options','_thread_call_enter',
                             '_thread_call_cancel_wait','_hes_sync_pair_sample','_hes_panel_dark',
                             '_mach_absolute_time','_absolutetime_to_nanoseconds','_snprintf','_hes_record'))
            quad=os.getenv('HES_BALDUR_DESKTOP')=='1'
            if quad:
                import hes_baldur
                assert (work/'display/HesFrameBaldur.c').read_text()==hes_baldur.kernel_sync(dvfs=dvfs)
                if dvfs:required.add('_hes_fp16_begin')
                required.remove('_FlushPoC_DcacheRegion')
                assert '_hes_sync_serial' in symbols and '_hes_sync_drain' in symbols
            assert required<=set(sync_refs) and not set(sync_refs)-required-{
                '_ml_get_interrupts_enabled','_get_preemption_level','___stack_chk_guard',
                '___stack_chk_fail','_bzero','_memset'},sync_refs
            assert '_hes_sync_pair' in symbols and '_hes_sync_assist' in symbols
            assert (b'MARK DPU SYNC4 ' if quad else b'MARK DPU SYNC2 ') in kernel.read_bytes()
        else:
            assert set(sync_refs)==required
        assert '_hes_sync_fp16' in symbols
        print('HES 1440x2304 FP16 region sync, XNU clean/invalidate and per-page fallback linked')
    if os.getenv('HES_FRAME_FLOW')=='1':
        assert os.getenv('HES_REGION_SYNC')==os.getenv('HES_HWSCHED_RENDER')=='1'
        assert (root/'hes/display/HesFrameFlow.h').read_text() in generated
        cpu=generated.index('hes_dpu_submit(scan)')
        assert cpu < generated.index('hesFlow.offer(',cpu) < generated.index('recordWork(true);')
        assert generated.index('hesFlow.confirm(') < generated.index('finishTransfer(request,false,confirmed);')
        fast_submit=os.getenv('HES_BALDUR_DESKTOP')=='1' and os.getenv('HES_DAILY')=='1'
        assert ('#define HES_GPU_FAST_SUBMIT 1' in generated)==fast_submit
        vote_stats=fast_submit and os.getenv('HES_ASYNC_GMU')=='1' and os.getenv('HES_BALDUR_DVFS')!='1'
        assert ('#define HES_RETIRE_VOTES 1' in generated)==vote_stats
        clients=vote_stats and os.getenv('HES_GMU_YIELD')!='1' and os.getenv('HES_GUARDED_SCANOUT')=='1'
        assert ('#define HES_ASYNC_CLIENT 1' in generated)==clients
        assert ('_hes_client_async_issued' in symbols.split())==clients
        flow_kernel=kernel.read_bytes()
        assert (b' g%x/%x/%x/%x/%x' in flow_kernel)==vote_stats
        assert all(key in flow_kernel for key in (b'MARK DPU FLOW ',b'MARK DPU LOAD '))
        for key in (b'MARK DPU OBS3 ',b'MARK DPU OBS3R ',b'MARK DPU KIND ',b'MARK DPU WALK '):
            assert (key in flow_kernel)==(not fast_submit),key
        del flow_kernel
        refs=set(subprocess.check_output(['xcrun','nm','-u',work/'display/NativeLegacyDisplay.o'],text=True).split())
        assert ('_hes_retire_votes' in refs)==vote_stats
        assert ('_hes_client_async_issued' in refs)==clients
        assert {'_native_adreno_cache_stats','_native_adreno_maint_phase','_hes_dpu_counts',
                '_hes_ws_submit_ok'}<=refs
        for name in ('_native_adreno_obs3_stats','_native_adreno_maint_kind','_native_adreno_maint_walk'):
            assert (name in refs)==(not fast_submit),name
        if os.getenv('HES_ASYNC_GMU')=='1':
            assert '_hes_gmu_worker_stats' in refs and '_hes_gmu_worker_stats' in symbols
        pressure=os.getenv('HES_FRAME_VOTE')=='1'
        assert ('#define HES_FRAME_VOTE 1' in generated)==pressure
        assert (b'MARK DPU PRESSURE ' in kernel.read_bytes())==pressure
        for name in ('_hes_gpu_frame_stamp','_hes_gpu_frame_samples'):
            assert (name in refs)==pressure and (name in symbols)==pressure
        print('Swap interval breakdown and independent device-wide GPU counters linked')
    if os.getenv('HES_GUARDED_SCANOUT')=='1':
        assert os.getenv('HES_FRAME_FLOW')==os.getenv('HES_CPU_SCANOUT')=='1'
        assert '#define HES_GUARDED_SCANOUT 1' in generated and 'hes-dpu=3' in entry['args'].split()
        assert '_hes_dpu_poll_us' in refs and '_hes_dpu_poll_us' in symbols
        assert 'setTimeoutUS(hes_dpu_poll_us())' in generated and b'MARK DPU PACE ' in kernel.read_bytes()
        start=generated.index('if(hes_dpu_borrow(surface,memory,hesLeaseTimer,&sourceId))')
        cpu=generated.index('IOMemoryMap *source=memory->map(')
        assert start < generated.index('hesFlow.offer(',start) < generated.index('hesPollFlip();',start) < cpu
        if '#define HES_GPU_PRESENT 1' in generated:
            assert 'hesHead=hesValidated.find(request)' in generated[:start]
            assert generated[start:cpu].count('hesSubmission={request,nullptr,hesHead.id')==2
            assert 'noteSurface(' not in generated and generated.count('hesValidated.reset();')==2
            assert 'traceId(request)!=job.seq' in generated
        else:
            assert 'hesSubmission={request,nullptr,traceId(request)' in generated[start:cpu]
        assert 'hes_sync_fp16(' not in generated[start:cpu] and 'convertHalfRows(' not in generated[start:cpu]
        direct='vsyncHz==60 && hes_hd224_rate()==120' if paced else 'vsyncHz==120'
        if high_panel:
            assert not paced and os.getenv('HES_QUEUED_SCANOUT')=='1'
            direct='(vsyncHz==120 || vsyncHz==165)'
            if os.getenv('HES_DFPS')=='1':
                direct='('+direct+' || vsyncHz==90 || vsyncHz==185 || vsyncHz==240 || (vsyncHz==60 && hes_dfps_slow()))'
                assert generated.count(direct)==2
        retained=generated.index(f'hesCopyView.take(source,regionSync && {direct},validatedCount());')
        assert cpu < generated.index('cost.reused=source && source==hesCopyView.previous;',cpu) < \
            generated.index('hes_sync_fp16(source->',cpu) < generated.index('convertHalfRows(hesTarget',cpu) < \
            generated.index('hes_dpu_submit(scan)',cpu) < retained < generated.index('OSSafeReleaseNULL(source);',retained)
        assert generated.count('hesCopyView.cancel();')==1 and 'Completion releaseView(hesCopyView);' in generated
        assert {'_hes_dpu_borrow','_hes_scanout_detach','_hes_dpu_evict','_hes_dpu_borrowed_latched'}<=refs
        guard_refs=set(subprocess.check_output(['xcrun','nm','-u',work/'display/HesDpu.o'],text=True).split())
        if os.getenv('HES_BALDUR_DESKTOP')=='1' and os.getenv('HES_DAILY')=='1':
            assert '#define HES_GPU_PRESENT 1' in generated
            stage=generated.index('if(primary && hesGpuMode()){',start)
            copy_at=generated.index('hes_dpu_gpu_copy(memory,half,false,&pendingProducer)',stage)
            assert start < stage < copy_at < generated.index('if(pendingProducer)hesRetryProducer(request);',copy_at) < cpu
            assert b'MARK DPU ROTATE ' in kernel.read_bytes()
            assert 'hes_dpu_gpu_copy(memory,memory->getLength()==1440ull*2304*8,true)' in generated
            assert generated[stage:cpu].rstrip().endswith('hesPollFlip();\n            return;\n        }')
            assert {'_hes_dpu_gpu_copy','_hes_dpu_gpu_latched'}<=refs
            assert '_hes_gpu_copy' in guard_refs
            assert {'_hes_gpu_copy','_hes_dpu_gpu_copy','_hes_dpu_gpu_latched'}<=set(symbols.split())
            print('HES primary direct + Adreno A2D copies for presentation and lease evacuation')
        assert {'_hes_scanout_claim','_hes_scanout_release','_hes_scanout_requested','_hes_scanout_no_writer'}<=guard_refs
        assert {'_hes_scanout_claim','_hes_scanout_release','_hes_scanout_requested','_hes_scanout_detach',
                '_hes_dpu_borrow','_hes_dpu_evict','_hesScanout'}<=set(symbols.split())
        assert all(tag in kernel.read_bytes() for tag in (b'MARK DPU PASS ',b'MARK DPU MISS ',b'MARK DPU EVICT_FAIL'))
        print('HES protected direct RGhA, page leases and emergency private scanout linked')
    else:
        assert '_hes_dpu_borrow' not in symbols
    if os.getenv('HES_PERSONA_DIAG')=='1' or (work/'display/HesDpu.o').exists():
        from hes_persona_adt import check as check_storage_mode
        diag=os.getenv('HES_PERSONA_DIAG')=='1'
        opts=tomllib.loads((work/'hes/board.toml').read_text())['payload']['adt']
        assert opts.get('persistent_data',False) is diag and opts['packed_data_ramdisk']
        assert not any(x.startswith('data-persist') for x in entry['args'].split())
        if diag:assert os.getenv('HES_AUTO_LOGIN')=='1' and 'hes-dpu=3' in entry['args'].split()
        check_storage_mode(adt,diag)
    if desktop:
        # Match the actual /defaults node the kernel queries in unix_startup.
        node=struct.pack('<32sI9s3x',b'name',9,b'defaults\0')
        assert adt.count(node)==1
        pos=adt.index(node)
        count,children=struct.unpack_from('<II',adt,pos-8)
        defaults={}
        for _ in range(count):
            key,n=struct.unpack_from('<32sI',adt,pos)
            key=key.rstrip(b'\0')
            pos+=36
            assert key not in defaults and pos+n<=len(adt)
            defaults[key]=adt[pos:pos+n]
            pos+=(n+3)&~3
        larger=os.getenv('HES_ALB_DAILY')=='1' and os.getenv('HES_HIGH_RAM')=='1'
        vnodes=65536 if larger else 32768
        assert defaults[b'kern.maxvnodes']==struct.pack('<I',vnodes)
        assert not any(s.startswith('hes-idle-smp=') for s in args)
        assert defaults.get(b'hes-idle-smp')==(struct.pack('<I',1) if larger else None)
        import hes_hygiene
        from hes_persona_adt import parse as parse_timing_adt
        hes_hygiene.verify_tree(args,parse_timing_adt(adt),os.getenv('HES_EDGE_INPUT')=='1',hes_hygiene.tracing())
        if larger:assert b'hes-idle-smp\0' in kernel.read_bytes()
        print('Packed ADT /defaults/kern.maxvnodes =',vnodes,'coherent WFI',int(larger))
        if store_probe:
            assert defaults[b'kern.vm_compressor']==struct.pack('<I',2)
            assert not any(a.startswith(('vm_compressor=', 'vm_compressor_scavenger_enabled=')) for a in args)
            assert '_vm_compressor_mode' in symbols.split()
            print('Data uses in-memory compression without swap files (kern.vm_compressor = 2)')
        assert all(('cpu%d'%i).encode()+bytes(1) in adt for i in range(8))
        assert adt.count(b'waiting\0')==7 and b'smc\0' in adt
    if edge:
        marker=struct.pack('<32sI',b'cluster-type',4)
        assert adt.count(marker)==8
        for i in range(8):
            pos=adt.index(struct.pack('<32sI',b'name',5)+f'cpu{i}'.encode()+bytes(1))-8
            count,children=struct.unpack_from('<II',adt,pos)
            pos+=8
            props={}
            for _ in range(count):
                key,n=struct.unpack_from('<32sI',adt,pos)
                pos+=36
                props[key.rstrip(bytes(1))]=adt[pos:pos+n]
                pos+=(n+3)&~3
            assert props[b'cluster-type']==struct.pack('<I',ord('E' if i<6 else 'P')),i
            assert props[b'reg']==struct.pack('<I',i*256 if i<6 else 65536+(i-6)*256),i
        print('Edge dispatch and per-CPU 6+2 affinity mapping verified')
    if 'HES_ICELAND_DISPLAY' in os.environ or 'HES_CA_BGRA' in os.environ:
        paired=hes_iceland_display.requested()
        if not outline:
            hes_iceland_display.check_adt(adt,paired)
        if paired:
            assert os.getenv('HES_ICELAND_CA')==os.getenv('HES_AIR_PACK')=='1' and metal
            hes_iceland_display.check_args(entry['args'].split())
            assert b'GPU VIEW verified=' in kernel.read_bytes()
            assert '_native_gop_gpu_offer' in symbols and '_native_gop_presenter_create' in symbols
            print('Shared display arguments match Iceland full-6subsys-v15')
            print('Iceland 26C5035r QuartzCore BGRA and layer ROI pair in packed ADT')
        else:
            assert not any(a.startswith(('fb-gpu=', 'fb-bgra=')) for a in entry['args'].split())
            if os.getenv('HES_BALDUR_BGRA')=='1':
                print('Baldur 26C5035r native BGRA, guarded scanout, original layer ROI')
            else:
                print('System QuartzCore pixel format and layer ROI retained in packed ADT')
    assert hashlib.sha384((work/'owner-set.bin').read_bytes()).digest() in adt
    if os.getenv('HES_DAILY')=='1':
        import hes_owner_check
        from hes_persona_adt import parse as parse_owner_adt
        print(hes_owner_check.verify(kernel.read_bytes(), parse_owner_adt(adt)['chosen',], (work/'owner-set.bin').read_bytes()))
    assert b'84581E99-85BE-4957-AC53-2947E887B3E4' in adt
    addon=t/'addon'
    addon.write_bytes(get(entry['path']+'.gpuaddon'))
    assert digest(addon)==digest(work/'bootshim.bin')
    rt=runpy.run_path('upstream/scripts/build-boot-runtime.py')
    hashes=rt['addon_hashes'](addon,t/'extracted')
    mic=os.getenv('HES_DAILY')=='1' and hes_daily.mic_enabled()
    user_tools=hes_daily.tools_count() if os.getenv('HES_DAILY')=='1' else 0
    assert len(hashes)==1+int(metal)+int(os.getenv('HES_DAILY')=='1')+user_tools+(hes_daily.audio_count() if mic else 0)
    if os.getenv('HES_DAILY')=='1':
        absent=t/'extracted/bin/unixnu-absentd'
        assert absent.is_file() and os.access(absent,os.X_OK)
        assert b'/private/var/ngpu/bin/unixnu-absentd\0' in kernel.read_bytes()
        subprocess.run(['codesign','--verify','--strict',absent],check=True)
        print('macOS unavailable-service helper verified in the boot addon')
        hes_daily.verify_native_ui(t/'extracted')
        hes_daily.verify_audio(t/'extracted',hashes)
        hes_daily.verify_tools(t/'extracted',hashes)
        for symbol in ('_hes_mic_request','_hes_mic_available','_hes_mic_hw_prepare','_hes_mic_hw_stop',
                       '_hes_mic_hw_lost','_hes_mic_hw_start_dec','_hes_dpa_offer','_hes_dpa_client',
                       '_hes_dpa_wanted','_hes_dpa_busy','_hes_dpa_engine','_hes_dpa_notify'):
            assert (symbol in symbols.split())==mic,symbol
        if mic:
            assert b'MARK DAILY DPAUDIO ' in body
            assert b'com.apple.private.audio.driver-host' in body and b'MARK DAILY MIC ' in body
        assert all(v in symbols for v in ('_hes_touch_stage','_hes_goodix_frames','_hes_touch_reason','_hes_usb_state'))
        for prop in (b'HESGoodixStage',b'HESUSBResult',b'HESWiFiSession',b'HESAudio',b'HESBluetooth'):
            assert prop+b'\0' in body,prop
        assert b'HESALSSamples\0' not in body
    if metal:
        folder=t/'extracted/GPUBundles'
        bundle=folder/'NativeAdrenoMetal.bundle'
        binary=bundle/'Contents/MacOS/NativeAdrenoMetal'
        assert (folder/'NativeAdrenoMetal.publish').read_bytes()==b'1\n'
        if os.getenv('HES_AIR_PACK')=='1':
            import hes_air_pack
            assert os.getenv('HES_A840_ONLY')=='1'
            hes_air_pack.verify_bundle(bundle)
            if os.getenv('HES_FRAME_FLOW')=='1':
                args=entry['args'].split()
                for key,env in [('ca-triple-buffer','HES_WS_TRIPLE'),('ca-free-wakeup','HES_DESKTOP_POOL'),('vsync-fixed','HES_FIXED_REFRESH')]:
                    assert [a for a in args if a.partition('=')[0]==key]==([key+'=1'] if os.getenv(env)=='1' else [])
                assert not any(a.partition('=')[0] in ('ci-mps','fb-gpu','fb-bgra',
                           'dpu-scanout','dpu-ubwc','dpu-vblank','gpu-owned-coherent') for a in args)
                assert f'return {desktop_rate}();' in generated
                assert 'if(fixed || locked==1){words[2]=interval;words[3]=machTime;}' in generated
                if os.getenv('HES_WS_TRIPLE')=='1':
                    plugin=binary.read_bytes()
                    assert all(key+b'\0' in plugin for key in (b'ca-triple-buffer=1',b'CA_FORCE_TRIPLE_BUFFERED_LATENCY',
                                                              b'CASetDebugOption',b'CAGetDebugOptionEnvVariableName'))
                print('HES compositor pacing arguments, measured HD224 rate and signed plugin checked')
            assert b'MARK TEX %u %x\0' in kernel.read_bytes()
            print('NativeMetal desktop texture status receiver linked')
            if os.getenv('HES_ICELAND_CA')=='1':
                plugin=binary.read_bytes()
                for flag in ('ca-triple-buffer=1','ca-free-wakeup=1','ci-mps=0'):
                    assert [a for a in entry['args'].split() if a.partition('=')[0]==flag.partition('=')[0]]==[flag]
                    assert flag.encode()+b'\0' in plugin
                assert b'CA_FORCE_TRIPLE_BUFFERED_LATENCY\0' in plugin and b'CI_ENABLE_MPS\0' in plugin
                print('Iceland CA pacing and Core Image flags present in boot entry and signed driver')
        else:
            assert digest(binary)==digest(root/'private/gpu/NativeAdrenoMetal.bundle/Contents/MacOS/NativeAdrenoMetal')
        if os.getenv('HES_A840_ONLY')=='1' and os.getenv('HES_AIR_PACK')!='1':
            cache=Path('Contents/Resources/air-cache')
            entries=sorted((bundle/cache).rglob('*.nmir3'))
            original=root/'private/gpu/NativeAdrenoMetal.bundle'/cache
            assert len(entries)==len(list(original.rglob('*.nmir3')))
            for shader in entries:
                assert struct.unpack_from('<4sIII',shader.read_bytes())==(b'NMAC',12,6,0x44050a31),shader
                assert digest(shader)==digest(original/shader.relative_to(bundle/cache))
            print('Verified A840 shader cache entries',len(entries))
        plugin_bytes=binary.read_bytes()
        if overlap:
            assert os.getenv('HES_RENDER_VERSION')==desktop_version(os.environ)
            present=os.getenv('HES_CLIENT_PRESENT')=='1'
            composer=os.getenv('HES_WS_FENCE')=='1'
            assert (b'HES_DISABLE_WS_FENCE_OVERLAP\0' in plugin_bytes)==composer
            if composer:
                assert present and b'MARK DPU FENCE ready' in kernel.read_bytes()
                print('HES compositor fence distinction and display completion wake linked')
            queued=os.getenv('HES_QUEUED_SCANOUT')=='1'
            assert (b'MARK DPU TAIL queued' in kernel.read_bytes())==queued
            if queued:
                assert composer
                print('HES ordered scanout writer history and full page validation linked')
            assert (b'HES_DISABLE_ORDERED_PRESENT\0' in plugin_bytes)==present
            if present:
                assert b'MARK DPU DRAWABLE %d %u' in kernel.read_bytes()
                print('HES A840 ordered drawable presentation and collision fallback linked')
            assert all(x+b'\0' in plugin_bytes for x in (b'NM_V2_WS_SYNC_CAW',b'NM_V2_WS_INLINE_COMMIT',
                b'beginExternalUpdate:usingSoftwareRenderer:',b'finishExternalUpdate:withFlags:debugInfo:'))
            print('HES staged WindowServer submit worker and finish drain in plugin')
        render_version=int(os.getenv('HES_RENDER_VERSION') or 0)
        if render_version>=10:
            assert render_version<=31
            assert (b'NATIVE_METAL_DISABLE_GMEM' in plugin_bytes.replace(b'NATIVE_METAL_DISABLE_GMEM_LRZ',b''))==(render_version>=11)
            import hes_metal_tiles
            assert (hes_metal_tiles.SWITCH.encode()+b'\0' in plugin_bytes)==(render_version>=18)
            assert (os.getenv('HES_TILE_BOUNDS')=='1')==(render_version>=18)
            assert (hes_metal_tiles.UI_SWITCH.encode()+b'\0' in plugin_bytes)==(render_version>=19)
            assert (os.getenv('HES_UI_PASSES')=='1')==(render_version>=19)
            if render_version>=18:
                work_marker=f'MARK DPU WK{render_version} ' if render_version>=19 else 'MARK DPU WORK '
                assert work_marker.encode() in kernel.read_bytes()
                print('HES A840 tile-local LOAD/STORE bounds and small UI routing linked')
            assert (hes_metal_tiles.SLICE_SWITCH.encode()+b'\0' in plugin_bytes)==(render_version>=20)
            assert (os.getenv('HES_SLICE_FENCE')=='1')==(render_version>=20)
            assert (hes_metal_tiles.WIDE_SWITCH.encode()+b'\0' in plugin_bytes)==(render_version>=22)
            assert (os.getenv('HES_WIDE_PASSES')=='1')==(render_version>=22)
            assert (os.getenv('HES_TURNIP_PASSES')=='1')==(render_version>=23)
            assert (hes_metal_tiles.TURNIP_SWITCH.encode()+b'\0' in plugin_bytes)==(render_version>=23)
            import hes_metal_runs
            assert (os.getenv('HES_ORDERED_PREFIX')=='1')==(render_version>=27)
            import hes_metal_reset
            assert (os.getenv('HES_SINGLE_RESET')=='1')==(render_version>=28)
            import hes_metal_parallel,hes_metal_ready,hes_metal_desktop
            assert (os.getenv('HES_DESKTOP_POOL')=='1')==(render_version>=31)
            # Rust string slices are length-delimited and can share a
            # literal pool with adjacent env names. Verify both names.
            for key in (b'NM_V2_DISABLE_DEFERRED_BO_FREE',b'NmV2BgFreeWorker'):
                assert (key in plugin_bytes)==(render_version>=31),key
            for key in (hes_metal_desktop.PRIVATE,hes_metal_desktop.SWITCH):
                assert (key.encode()+b'\0' in plugin_bytes)==(render_version>=31)
            if render_version>=31:
                assert b'ca-free-wakeup=1\0' in plugin_bytes and b'nextWakeupTime\0' in plugin_bytes
                assert b'kern.hes_compositor_hz\0' in plugin_bytes
                print('HES GPU private UBWC first use, retirement, desktop pool and per-display wakeup linked')
            assert (os.getenv('HES_READY_TEXTURES')=='1')==(render_version>=30)
            assert (hes_metal_ready.SWITCH.encode()+b'\0' in plugin_bytes)==(render_version>=30)
            assert (os.getenv('HES_PARALLEL_RESET')=='1')==(render_version>=29)
            assert (hes_metal_parallel.hes_metal_wc.SWITCH.encode() in plugin_bytes)==(render_version>=29)
            assert (b'HES_DISABLE_WS_SCHEDULED\0' in plugin_bytes)==(render_version>=29)
            assert (hes_metal_parallel.SWITCH.encode()+b'\0' in plugin_bytes)==(render_version>=29)
            assert (hes_metal_reset.SWITCH.encode()+b'\0' in plugin_bytes)==(render_version>=28)
            assert (hes_metal_runs.PREFIX_SWITCH.encode()+b'\0' in plugin_bytes)==(render_version>=27)
            assert (os.getenv('HES_FETCH_RUNS')=='1')==(render_version>=26)
            assert (hes_metal_runs.SWITCH.encode()+b'\0' in plugin_bytes)==(render_version>=26)
            assert (os.getenv('HES_TILE_ORDER')=='1')==(render_version>=25)
            assert (hes_metal_tiles.ORDER_SWITCH.encode()+b'\0' in plugin_bytes)==(render_version>=25)
            assert (os.getenv('HES_PASS_COST')=='1')==(render_version>=24)
            assert (hes_metal_tiles.COST_SWITCH.encode()+b'\0' in plugin_bytes)==(render_version>=24)
            if render_version>=22 and os.getenv('HES_DAILY')=='1':
                program=kernel.read_bytes()
                assert b'GATE\0' in program and b'RESUME\0' in program
                touch=work/'display/touch/HesTouchBoard.o'
                assert '_hes_panel_dark' in subprocess.check_output(['nm','-u',touch],text=True).split()
                if os.getenv('HES_FRAME_VOTE')=='1':
                    assert b'MARK DPU TAP ' in program and b'MARK DPU DRAG ' in program
                if os.getenv('HES_TOUCH_DIAG')=='1':
                    assert b'MARK THP HOLD %u %u %u %u t%u\0' in program
                    print('HES Goodix adaptive touch hold and release counters linked')
                print('HES Goodix lit reference and release after display wake linked')
            assert (hes_metal_tiles.CHAIN_SWITCH.encode()+b'\0' in plugin_bytes)==(render_version>=21)
            assert (os.getenv('HES_PASS_CHAIN')=='1')==(render_version>=21)
            if render_version>=19:
                assert b'BALDUR_WS_ROUTE\0' in plugin_bytes
                print(f'HES A840 WindowServer FP16 route and v{render_version} work counters linked')
        if render_version>=12:
            import hes_quartz
            hes_quartz.from_plugin(plugin_bytes)
        assert b'Adreno840' in plugin_bytes and b'Adreno (TM) 840' in plugin_bytes
        # Clang folds the single Mesa row into _fd_dev_info_raw on arm64e.
        # ldr x8,[x0,#8]; mov x9,#0xa31; movk x9,#0x4405,lsl #16;
        # movk x9,#0xffff,lsl #32; cmp x8,x9
        match840 = bytes.fromhex('080440f9 294681d2 a980a8f2 e9ffdff2 1f0109eb')
        assert (0xffff44050a31).to_bytes(8,'little') in plugin_bytes or match840 in plugin_bytes
        assert b'Qualcomm Adreno 840 (NativeMetal V2)' in plugin_bytes
        for name in (b'Adreno 740', b'Adreno740', b'Adreno 750', b'Adreno750'):
            assert name not in plugin_bytes, f'Unexpected legacy Metal device name: {name!r}'
        assert plugin_bytes.count(b'Adreno (TM) ') == 1, 'Require only A840 in the Mesa device table'
        lower_plugin = plugin_bytes.lower()
        for legacy in (b'opd2404', b'sm8650', b'ubwc4-ios#', b'nm_disable_ubwc_scanout'):
            assert legacy not in lower_plugin, f'Unexpected legacy scanout profile: {legacy!r}'
        for forbidden in (b'NM_A810_', b'Adreno810', b'Adreno (TM) 810', b'a810_sysmem_only',
                          (0xffff44010000).to_bytes(8,'little')):
            assert forbidden not in plugin_bytes, 'Unexpected A810 profile. Rebuild with HES_A840_ONLY=1'
        subprocess.run(['codesign','--verify','--strict',bundle],check=True)
        sig=subprocess.check_output(['codesign','-dvvvv',binary],stderr=subprocess.STDOUT)
        assert b'Page size=4096' in sig
    helper=(t/'extracted/bootshim/apfs_boot_util').read_bytes()
    if os.getenv('HES_IDLE_POWER')=='1':
        import hes_user_idle
        assert hes_user_idle.NAME.encode() in helper and hes_user_idle.BASE.encode() in helper
        assert hes_user_idle.DATA in helper
        import hes_location
        if hes_location.enabled():
            hes_location.verify_shim(helper)
            xnu=kernel.read_bytes()
            assert all(k in xnu for k in (b'locationd-state-fix',b'/usr/libexec/locationd',b'OS_ACTIVITY_MODE=off'))
            assert all(a=='locationd-state-fix=1' for a in entry['args'].split() if a.startswith('locationd-state-fix='))
            print('HES M6 Wi-Fi location job and 26C5035r reachability fix verified')
        land=os.getenv('HES_LANDSCAPE')=='1'
        for marker in (hes_user_idle.LOGIN,hes_user_idle.ARG.encode(),b'SLSSetDisplayRotation',
                       b'CGDisplayRotation',b'CGDisplayBounds',b'CGDisplayIsBuiltin',
                       b'CGDisplayVendorNumber',b'CGDisplayModelNumber',b'GPU PROBE HES %s'):
            assert (marker in helper)==land
        if land:print('HES landscape login, rotation check and native display timing verified')
        print('HES M6 user media policy in RAM bootstrap verified')
    assert b'apfs_boot_util (owner)' in helper and b'HES OD seed status=' not in helper
    guest_seed=get(entry['initrd'])
    if os.getenv('HES_EXTERNAL_SEED')=='1':
        import hes_external
        extra_network=hes_daily.boot_network()
        guest_seed=hes_external.verify(hes_daily.work()/'hes-data.bin',guest_seed,
                                       expected_network=extra_network)
        if extra_network:
            assert '_hes_read_saved_wifi' in symbols and extra_network[37:] not in kernel.read_bytes()
        assert guest_seed==(hes_daily.work()/'data-hes-daily.dbr').read_bytes()
    assert b'OpenDirectory' in guest_seed and b'Search.plist' in guest_seed
    if metal:
        if os.getenv('HES_QUIET_BOOT')=='1':
            # No plugin load or diagnostic child on the mount path. The
            # separate Aqua invocation can notify the live user domain.
            assert all(k not in helper for k in (b'--hes-metal-check',b'_dlopen_preflight',
                       b'OBJC_CLASS_$_NativeAdrenoMetalDevice',b'GPU PROBE LOAD ',b'GPU PROBE access='))
            # The sole optional mount-time message confirms the exact M6
            # locationd override removal. Do not accept other probe strings.
            import hes_location
            loc=b'GPU PROBE HES WLANLOC restore\0'
            assert helper.count(loc)==int(hes_location.enabled())
            quiet=helper.replace(loc,b'')
            if os.getenv('HES_LANDSCAPE')=='1':
                assert quiet.count(b'GPU PROBE')==quiet.count(b'GPU PROBE HES %s rc=%d rot=%d wh=%ux%u\0')==1
                assert all(k in helper for k in (b'_posix_spawn\0',b'/bin/launchctl\0',
                    b'gui/501/com.apple.mediaanalysisd\0',b'gui/501/com.apple.photoanalysisd\0',
                    b'--hes-landscape\0',b'/Users/hes\0',b'disable\0',b'bootout\0'))
            else:
                assert b'GPU PROBE' not in quiet and b'_posix_spawn' not in helper
        else:
            assert b'GPU PROBE access=' in helper and b'_dlopen_preflight' in helper
            assert b'GPU PROBE LOAD ' in helper and b'OBJC_CLASS_$_NativeAdrenoMetalDevice' in helper
            assert all(s in helper for s in (b'_dlopen\0',b'_dlsym\0',b'_posix_spawn\0'))
        assert b'GPU LINK ' in kernel.read_bytes() and b'OD DB ' in kernel.read_bytes()
        assert '_hes_load_status' in symbols and '_hes_critical' in symbols
        assert '_hes_loader_result' in symbols and '__ZL13hesRouteTicks' in symbols
        if os.getenv('HES_QUIET_BOOT')=='1':
            assert b'AUTH OK ' not in kernel.read_bytes()
            probe=(work/'display/HesProbe.cpp').read_text()
            assert '#define HES_QUIET_BOOT 1' in probe and 'hesRunAndReturn(reinterpret_cast<volatile uint32_t *>(maps[0]->getVirtualAddress()))' in probe
        else:
            assert b'AUTH OK ' in kernel.read_bytes()
        assert b'HES LATE PANIC' in kernel.read_bytes() and '_hes_panic_sent' in symbols
        assert b'hes-panic-fastboot' in kernel.read_bytes() and '_hes_panic_to_fastboot' in symbols
        assert b'OD mkdir ' not in kernel.read_bytes()
        if os.getenv('HES_ALB_DAILY')=='1':assert '_hes_gic_test223' not in symbols
        for legacy in ('_hes_dma_sink243','_hes_event_target243','_hes_caller243','_hes_regs243','_hes_dma_record243'):
            assert legacy not in symbols, legacy
        assert struct.unpack_from('<8sIIQ',get(entry['initrd'])) == (b'DBRDISK1',1,4096,1<<34)
        print('16 GiB writable sparse RAM Data path and nonpersistent boot arguments verified')
    # CodeDirectory.pageSize is log2(bytes). codesign -d omits it on some hosts.
    cd=helper.index(bytes.fromhex('fade0c02'))
    assert helper[cd+39]==page_size.bit_length()-1
    if os.getenv('HES_DPU')=='1' or (work/'display/HesDpu.o').exists():
        args=entry['args'].split()
        half='_hes_dpu_rgba16' in symbols
        assert [a for a in args if a.startswith('hes-dpu=')]==['hes-dpu=3' if half else 'hes-dpu=2']
        heart=[a for a in args if a.startswith('hes-heart=')]
        if os.getenv('HES_HEART')=='0':
            assert not heart, 'Unexpected on-screen heartbeat argument'
        if os.getenv('HES_PANEL')=='0':
            assert not {'_hes_panel_cpu','_hes_panel_gpu','_hes_panel_usb_done'}.intersection(symbols), 'Unexpected diagnostic panel'
        if os.getenv('HES_HEART')=='1' or heart:
            assert heart==['hes-heart=1']
            panel=os.getenv('HES_PANEL')=='1' or '_hes_panel_usb_done' in symbols
            if panel:
                assert all(n in symbols for n in ('_hes_panel_gpu','_hes_panel_cpu','_hes_wait_stats','_hes_panel_usb_done'))
                assert b'HES1 %u %u' in kernel.read_bytes()
            assert '_hes_diag_contacts' in symbols and b'hes-heart\0' in kernel.read_bytes()
            refs=subprocess.check_output(['xcrun','nm','-u',work/'display/HesDpu.o'],text=True).split()
            inputs={'_hes_panel_cpu','_hes_panel_gpu','_hes_wait_stats','_hes_diag_touch','_hes_preempt_slow'} if panel else {'_hes_diag_contacts'}
            assert inputs|{'_hes_ws_submit_ok','_hes_ws_submit_fail','_kernel_thread_start'} <= set(refs)
        if os.getenv('HES_DPU')=='1':assert half
        assert not any(a.startswith('dpu-scanout=') for a in args)
        names={'_hes_dpu_'+n for n in ('start','sync','boot','bgra','target','commit')}
        if half:
            names.add('_hes_dpu_rgba16')
            if 'HesSourceSample.h' in (work/'display/NativeLegacyDisplay.cpp').read_text():
                assert b'MARK SCAN %u %s corner=%u grid=%u' in kernel.read_bytes()
                if 'MARK TRIO ' in (work/'display/NativeLegacyDisplay.cpp').read_text():
                    names.add('_hes_dpu_front')
                    assert '_hes_panic_bgra' in symbols
                    assert '_hes_panic_bgra' in subprocess.check_output(['xcrun','nm','-u',work/'display/HesDpu.o'],text=True).split()
                    assert b'MARK TRIO %u s=%u%u%u' in kernel.read_bytes()
                    if 'HesSurfaceSync.h' in (work/'display/NativeLegacyDisplay.cpp').read_text():
                        assert all(m in kernel.read_bytes() for m in (b'MARK FLOW %u',b'MARK TAP %u',b'MARK HOLD %u'))
                        if 'MARK RT ' in (work/'display/NativeLegacyDisplay.cpp').read_text():
                            assert all(m in kernel.read_bytes() for m in (b'MARK RT %u',b'MARK MIX %u'))
                        assert '_hesSurfaceHistory' in symbols
                        print('Producer writer history, per-frame guard and source traces linked')
                    print('Alternating confirmed slots and CPU panic scanout linked')
                print('Read-only direct surface sampling linked')
            assert b'MARK DPU INPUT' in kernel.read_bytes()
            if os.getenv('HES_CPU_SCANOUT')=='1' or b'RGBA16' not in kernel.read_bytes():
                # BTI c, mov w0,#0, ret in both linked direct-scanout hooks.
                for hook in ('_hes_dpu_bgra','_hes_dpu_rgba16'):
                    addr=int(re.search(r'(?m)^([0-9a-f]+) S '+hook+r'$',symbols)[1],16)
                    assert native.read(addr,12)==struct.pack('<III',0xd503245f,0x52800000,0xd65f03c0)
                assert not heart
                if '_hes_gpu_copy' in symbols.split():
                    print('Adreno A2D enabled, both unguarded direct hooks and heartbeat disabled')
                else:
                    print('CPU fallback with both unguarded direct hooks disabled and no heartbeat verified')
            else:
                assert b'RGBA16' in kernel.read_bytes()
        assert names<=set(symbols.split()) and page_size==4096
        assert names<=set(subprocess.check_output(['xcrun','nm','-u',work/'display/NativeLegacyDisplay.o'],text=True).split())
        assert b'MARK DPU ' in kernel.read_bytes()
        subprocess.run([sys.executable,'-B','hes/scripts/check-hes-display.py'],check=True)
        print('HES DPU board, boot argument, presenter imports and kernel hooks verified')
    scale=os.getenv('HES_DESKTOP_SCALE','2')
    assert scale in ('2','3')
    assert {'vsync=60','fb-half=2'}<=set(entry['args'].split())
    assert [v for v in entry['args'].split() if v.partition('=')[0]=='offline-legacy-unit-scale']==['offline-legacy-unit-scale='+scale]
    print('Verified packed desktop scale '+scale+'x')
    if os.getenv('HES_HD224_120')=='1':
        assert '_hes_hd224_rate' in symbols
        if high_panel:
            assert '_hes_compositor_hz' in symbols.split() and b'MARK DPU CAHZ' in kernel.read_bytes()
            assert '__atomic_store_n(&hes_compositor_hz,int(hz),__ATOMIC_RELEASE);' in generated
        if os.getenv('HES_HIDPI')=='1' or os.getenv('HES_TABLET_UI')=='1':
            assert b'RATECHECK' in kernel.read_bytes() and b'DCSSEQ' in kernel.read_bytes()
            assert generated.count(f'unsigned hz={desktop_rate}();')==2
            assert f'return {desktop_rate}();' in generated
            if paced:
                assert '_hes_desktop_rate' in symbols and 'return panel==120?60:panel;' in generated
                assert 'if(hz<60 || hz>240)return true;' in generated
                assert generated.count('vsyncHz==60 && hes_hd224_rate()==120')==2
                reports=re.findall(r'hesFlow\.offer\([^;]+;',generated)
                assert len(reports)>=2 and all(s.endswith(',hes_hd224_rate());') for s in reports)
                print('HES fixed 60 Hz desktop, measured HD224 scanout gate and physical latch telemetry linked')
            elif os.getenv('HES_QUEUED_SCANOUT')=='1':
                # The legacy boot argument is also used by the recovery
                # framebuffer. The HES primary must take all three rates
                # from the measured panel, including its real 60 Hz fallback.
                assert '_hes_desktop_rate' not in symbols
                assert 'PE_parse_boot_argn("vsync",' not in generated
                assert 'unsigned hz=native_legacy_refresh_hz();' in generated
                assert generated.count('vsyncHz==120')==2
                assert 'vsync-fixed=1' in entry['args'].split()
                if high_panel:
                    assert generated.count('(vsyncHz==120 || vsyncHz==165)')==2
                    panel_image=kernel.read_bytes()
                    assert b'HIGHBACK\0' in panel_image and b'MARK DPU CAD165 ' in panel_image
                    if os.getenv('HES_DFPS')=='1':
                        assert {'_hes_dfps_rate','_hes_dfps_busy','_hes_dfps_slow','_hes_dfps_status','_hes_dfps_request'}<=set(symbols.split())
                        assert all(k in panel_image for k in (b'HESRefreshStatus',b'HESRefreshMode',b'HESRefreshKeep'))
                        for hz in (60,90,120,165,185,240):
                            assert f'unsigned hd{hz}[]' in (work/'display/HesRates.h').read_text()
                        assert 'const unsigned hz=hes_dfps_rate();' in generated
                        assert 'if(hz && !hes_dfps_busy() && hz!=vsyncHz)' in generated
                        assert all(tag in panel_image for tag in (b'DFPSOK\0',b'DFPSBACK\0',b'DFPSREST\0'))
                        print('HES HD224 runtime DFPS, confirmed TE, restore and primary vsync linked')
                    del panel_image
                    assert 'unsigned hd165[]' in (work/'display/HesRates.h').read_text()
                else:
                    assert 'vsyncHz==165' not in generated
                print('HES HD224 native %d Hz desktop timing, EDID and vsync tied to measured panel'%
                      (165 if high_panel else 120))
            assert generated.index('hes_dpu_start(video.v_baseAddr,width,height') < generated.index('!publishDisplayAttributes(width,height)')
        else:
            assert os.getenv('HES_AREA54')=='1'
        assert b'HERTZ' in kernel.read_bytes() and b'RATEBACK' in kernel.read_bytes()
        print('HD224 measured 165 Hz switch with 120/60 Hz fallback linked' if high_panel else
              'HD224 measured 120 Hz switch and 60 Hz fallback linked')
    if os.getenv('HES_AREA54')=='1':
        assert scale=='3' and os.getenv('HES_DPU')==os.getenv('HES_MEDIUM_SCALE')=='1'
        assert b'HES-Desktop-1800x2880' in kernel.read_bytes()
        print('1800x2880 desktop with 5:4 area filter linked')
    elif os.getenv('HES_MEDIUM_SCALE')=='1':
        assert scale=='2' and os.getenv('HES_DPU')=='1'
        assert b'HES-Desktop-1200x1920' in kernel.read_bytes()
        print('Medium 1200x1920 desktop on physical 1440x2304 scanout linked')
    subprocess.run(['codesign','--verify','--strict',t/'extracted/bootshim/apfs_boot_util'],check=True)
    original=Path(os.environ.get('HES_SYSTEM_TRUST','private/d105-work/system-trust.bin'))
    assert digest(original)=='002db2e6ee9000c891bad43247bfa9c55ad6d3b2ee62e6c0b9e1965e78926da6'
    if os.getenv('HES_DAILY')=='1':
        hashes=sorted(hashes+hes_daily.code_hashes())
    rt['script']('trust-append-module.py',original,t/'trust',*hashes)
    assert get(entry['path']+'.trustcache')==(t/'trust').read_bytes()==(work/'trust.bin').read_bytes()
    chunks=56 if os.getenv('HES_DAILY')=='1' else 48
    assert fat.stat().st_size==chunks*hes_lzma.SIZE
    print(chunks,'LZMA chunks, boot entry, args, OS kernel, RAM Data, root identity and trust cache OK',flush=True)
    (t/'private').mkdir()
    (t/'private/hes-d121').symlink_to(out,target_is_directory=True)
    subprocess.run([shim_python,root/'hes/scripts/test-shim-d88.py'],cwd=t,env=dict(os.environ,HES_REV='121'),check=True)
subprocess.run([sys.executable,'hes/scripts/check-hes-e1.py',build],check=True)
(release/'SHA256SUMS').write_text(''.join(f'{h}  {name}\n' for name,(_,h) in imgs.items()))
subprocess.run(['shasum','-a','256','-c','SHA256SUMS'],cwd=release,check=True)
if os.getenv('HES_HIGH_RAM')=='1':
    # The early translation tables can fit while KMEM claims overflow.
    # Replay both from the signed-off payload before publishing the report.
    subprocess.run([shim_python,'-B',root/'hes/scripts/test-high-ram.py',build],
                   check=True)
if os.getenv('HES_S1_FOUR_READS')=='1':
    subprocess.run([shim_python,'-B',
                    root/'hes/scripts/test-s1-revoke-linked.py',kernel],check=True)
if os.getenv('HES_INTF_120')=='1':
    subprocess.run([shim_python,'-B',
                    root/'hes/scripts/test-intf-linked.py',kernel],check=True)
if os.getenv('HES_REGION_SYNC')=='1':
    subprocess.run([shim_python,'-B',
                    root/'hes/scripts/test-frame-sync-linked.py',kernel],check=True)
if os.getenv('HES_HID_SLOT_IDS')=='1':
    subprocess.run([shim_python,'-B',
                    root/'hes/scripts/test-hid-ids-linked.py',kernel],check=True)
if os.getenv('HES_YK_DAILY')=='1':
    print(f'Unsigned YkNyaZ daily test ({len(img)} bytes). Compare against the direct-boot reference before use.')
else:
    print(f'Raw payload ({len(img)} bytes) is a build input only. '
          'Verify the complete 96 MiB boot_a separately with hes_avb.py --verify.')
