from pathlib import Path
import json,os,re,sys,struct,subprocess
sys.path.insert(0,'upstream/kits/XnuPrelink')
from kc_image import Image,signed
d=Path(sys.argv[1] if len(sys.argv)>1 else 'private/d102-work')
data=(d/'kernel.macho').read_bytes()
kc=Image(data)
def module(name): return Image(data,kc.entries[name][1])
kernel=module('com.apple.kernel')
names={name:a for a,group in kernel.symbols().items() for name in group}
print([x for x in kc.entries if 'Surface' in x or 'MobileGraphics' in x])
for n in ('_native_legacy_display_probe','_native_legacy_display_late_probe','_native_legacy_stage'):
    assert n in names,n
if all(os.getenv(k)=='1' for k in ('HES_JOINT_USB','HES_DESKTOP','HES_STORE_PROBE')):
    counters={'_hes_ws_activity','_hes_ws_bsd','_hes_ws_count','_hes_watchdog_exits','_hes_dock_snapshot'}
    if os.getenv('HES_DPU')=='1':
        counters.update(('_hes_dpu_counts', '_hes_clock_sample'))
    imports=set(subprocess.check_output(['xcrun','nm','-u',d/'display/IcelandLegacyDisplayProbe.o'],
                                        text=True).split())
    assert counters <= imports, counters-imports
    assert counters <= names.keys(), counters-names.keys()
    goodix=os.getenv('HES_GOODIX')=='1'
    assert ('_hes_touch_boot' in names)==goodix
    for symbol in ('_hes_touch_stage','_hes_touch_path'):
        assert (symbol in imports)==goodix, symbol
        assert (symbol in names)==goodix, symbol
    live=os.getenv('HES_TOUCH_DIAG')=='1'
    assert ('_hes_touch_live' in imports)==live and ('_hes_touch_live' in names)==live
    for option,symbol in (('HES_TOUCH_STABILITY','_hes_touch_stability'),
                          ('HES_TOUCH_QUIET_START','_hes_touch_quiet'),
                          ('HES_HID_QUEUE_DIAG','_hes_hid_queue_snapshot')):
        enabled=os.getenv(option)=='1'
        assert (symbol in imports)==enabled and (symbol in names)==enabled, symbol
    if os.getenv('HES_HID_QUEUE_DIAG')=='1':
        assert '_hes_start_hid_queue_diag' in names
        family=module('com.apple.iokit.IOHIDFamily')
        strings=b''.join(family.read(s['va'],s['size']) for s in family.sections if s['name']=='__cstring')
        for key in (b'IOHIDEventServiceUserClient',b'DebugState',b'EventQueue',b'EnqueueEventCount',
                    b'DroppedEventCount',b'head',b'tail',b'NotificationCount'):
            assert key+b'\0' in strings,key
    if goodix:
        assert kernel.read(names['_hes_touch_stage'],4)==struct.pack('<I',1)
    print('Desktop USB diagnostics linked, Goodix configuration verified')
targets=re.findall(r'^\.set (\S+), (0x\w+)',(d/'display/original-addresses.S').read_text(),re.M)
errors=[]
for name,address in targets:
    if not name.endswith('.original'):continue
    pc=names[name.removesuffix('.original')]+4
    op=struct.unpack('<I',kernel.read(pc,4))[0]
    dest=pc+4*signed(op&0x3ffffff,26)
    if op>>26!=5 or dest!=int(address,16): errors.append((name,hex(dest),address))
print(len(targets),len(errors),errors[:2])
mode='__ZNK19NativeLegacyDisplay9get_blockEP4taskjjPKyjPhm'
typed=(d/'display/HesFramebufferBase.h').is_file()
assert (mode in names)==typed
if typed:
    # The active mode method replaces exactly one original 26C5035r
    # binding. Verify the final table independently of the C++ object.
    abi=json.loads((d/'display/combined.json').read_text())
    assert abi['build']=='26C5035r' and len(abi['slots'])==483
    slide=int(abi['collection_slide'],16)
    family={int(a,16) for _,a in targets}
    table=names['__ZTV19NativeLegacyDisplay']+16
    overrides={333:mode,470:'__ZN19NativeLegacyDisplay16opaque470_169538Ev',
               471:'__ZN19NativeLegacyDisplay16opaque471_150913Ev'}
    for index,(original,tag) in enumerate(abi['slots']):
        entry,=struct.unpack('<Q',kernel.read(table+8*index,8))
        assert entry>>63 and (entry>>48)&7==1 and (entry>>32)&0xffff==int(tag,16),index
        if index in overrides:
            assert kc.base+(entry&0xffffffff)==names[overrides[index]],index
        if index==333:assert int(original,16)+slide not in family
        if index==471:assert int(original,16)+slide in family
    print('HES 483 linked IOMFB entries, mode and independent query / queue ownership OK')
assert len(targets)==(213 if typed else 214) and not errors
for n in ['com.apple.iokit.IOMobileGraphicsFamily','com.apple.iokit.IOSurface']:
    assert n in kc.entries
sections=[s for n in kc.entries if n!='com.apple.kernel' for s in module(n).sections]
for name,address in targets:
    va=int(address,16)
    assert any(s['va']<=va<s['va']+s['size'] for s in sections),(name,address)
print('All display targets within packaged extension sections')
eth=d/'display/ethernet/eth-addresses.S'
if eth.exists():
    for entry in ('com.apple.iokit.IONetworkingFamily','com.apple.iokit.IOTimeSyncFamily'):
        assert entry in kc.entries,entry
    net=module('com.apple.iokit.IONetworkingFamily').sections
    refs=re.findall(r'^\.set (\S+), (0x\w+)',eth.read_text(),re.M)
    assert refs and '_sheng_ethernet_probe' in names
    for sym,addr in refs:
        dest=int(addr,16)
        assert any(s['va']<=dest<s['va']+s['size'] for s in net),(sym,addr)
        if sym.endswith('.original'):
            pc=names[sym.removesuffix('.original')]+4
            op=struct.unpack('<I',kernel.read(pc,4))[0]
            assert op>>26==5 and pc+4*signed(op&0x3ffffff,26)==dest,sym
    print('Ethernet targets and branches verified',len(refs))
