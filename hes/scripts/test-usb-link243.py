"""Check the actual kernel collection, independently of device scan results."""
import hashlib,json,subprocess,sys
from pathlib import Path
work=Path(sys.argv[1])
meta=json.loads((work/'kernel.json').read_text())
kernel=work/'kernel.macho'
assert meta['mapping_complete'] and not meta['missing'] and not meta['stubbed']
assert hashlib.sha256(kernel.read_bytes()).hexdigest()==meta['candidate_sha256']
required={'com.apple.driver.AppleUSBXDCI','com.apple.iokit.IOUSBHostFamily','com.apple.iokit.IOUSBDeviceFamily'}
assert required.issubset(meta['closure'])
symbols=subprocess.check_output(['nm',str(kernel)],text=True)
defined={line.split()[-1] for line in symbols.splitlines() if len(line.split())==3 and line.split()[1]!='U'}
for name in ('AppleUSBXDCI','IOUSBHostDevice','QcomDwc3Nub','QcomDwc3Xdci'):
    assert f'__ZN{len(name)}{name}10gMetaClassE' in defined,name
print('D243 USB bundles and four metaclass definitions verified')
print('Excluded USB matching personalities:',[s for s in meta['personalities_dropped'] if 'USB' in s])
import re,struct
sys.path.insert(0,'upstream/kits/XnuPrelink')
from kc_image import Image,signed
data=kernel.read_bytes()
kc=Image(data)
native=Image(data,kc.entries['com.apple.kernel'][1])
names={name:addr for addr,group in native.symbols().items() for name in group}
assert '_hes_attach_xdci' in names and '__GLOBAL__sub_I_HesXdci.cpp' in names
xdci=Image(data,kc.entries['com.apple.driver.AppleUSBXDCI'][1])
targets=re.findall(r'^\.set (\S+), (0x\w+)',(work/'display/usb/usb-addresses.S').read_text(),re.M)
family=Image(data,kc.entries['com.apple.iokit.IOUSBDeviceFamily'][1])
abi=json.loads(Path('iceland/package/usb-xdci-26C5035r.json').read_text())
slide=int(abi['collection_slide'],16)
allowed={int(a,16)+slide for a,_ in abi['slots']}|{int(a,16)+slide for a in abi['bindings'].values()}
previous=dict(re.findall(r'^\.set (\S+), (0x\w+)',Path('private/d226-work/display/usb/usb-addresses.S').read_text(),re.M))
assert len(previous)==121
previous.pop('__ZNK12AppleUSBXDCI11getWorkLoopEv.original')

obj=subprocess.check_output(['otool','-tvV',str(work/'display/usb/HesXdci.o')],text=True)
for method,offset in [('13setPowerStateEmP9IOService',0x828),('31initialPowerStateForDomainStateEm',0x838),('22powerStateWillChangeToEmmP9IOService',0x848),('21powerStateDidChangeToEmmP9IOService',0x850)]:
    address,auth=abi['slots'][offset//8-2]
    assert int(previous.pop('__ZN12AppleUSBXDCI'+method+'.original'),16)==int(address,16)+slide
    code=obj.split('__ZN12QcomDwc3Xdci'+method+':',1)[1].split('\n__',1)[0]
    # setPowerState records the return value, so it cannot tail-call the driver.
    branch='blraa' if offset in (0x828,0x850) else 'braa'
    assert f'#{offset:#x}]' in code and f'#{int(auth,16):#x},' in code and branch in code
# Slot 379 forwards controllerReset through the original vtable.
address,auth=abi['slots'][379]
assert int(previous.pop('__ZN12AppleUSBXDCI16opaque379_144478Ev.original'),16)==int(address,16)+slide
reset=obj.split('__ZN12QcomDwc3Xdci16opaque379_144478Ev:',1)[1].split('\n__',1)[0]
assert '#0xbe8]' in reset and f'#{int(auth,16):#x},' in reset and 'blraa' in reset
address,auth=abi['slots'][353]
assert int(previous.pop('__ZN12AppleUSBXDCI16opaque353_264454Ev.original'),16)==int(address,16)+slide
ep0=obj.split('__ZN12QcomDwc3Xdci16opaque353_264454Ev:',1)[1].split('\n__',1)[0]
assert '#0xb18]' in ep0 and f'#{int(auth,16):#x},' in ep0 and 'blraa' in ep0
for idx,old,method in [(356,'16opaque356_120090Ev','19sendEndpointCommandEijtbbjjj'),(358,'16opaque358_140570Ev','7readRegEj'),(359,'16opaque359_117508Ev','8writeRegEjj')]:
    address,auth=abi['slots'][idx]
    assert int(previous.pop('__ZN12AppleUSBXDCI'+old+'.original'),16)==int(address,16)+slide
    bridge=obj.split('__ZN12QcomDwc3Xdci'+method+':',1)[1].split('\n__',1)[0]
    assert f'#{idx*8+16:#x}]' in bridge and f'#{int(auth,16):#x},' in bridge and 'blraa' in bridge
assert len(targets)==111 and dict(targets)==previous
print('Verified four native PM vtable calls')
body=obj.split('__ZNK12QcomDwc3Xdci11getWorkLoopEv:',1)[1].split('\n__',1)[0]
assert '#0x6c8' in body and 'blraa' in body and '__ZTV12AppleUSBXDCI' in previous
for symbol,raw in targets:
    va=int(raw,16)
    if symbol.endswith('.original'):
        pc=names[symbol.removesuffix('.original')]+4
        op=struct.unpack('<I',native.read(pc,4))[0]
        assert op>>26==5 and pc+4*signed(op&0x3ffffff,26)==va,symbol
    assert va in allowed,(symbol,raw)
    # Inherited IOUSBDeviceController implementations live in IOUSBDeviceFamily.
    assert any(s['va']<=va<s['va']+s['size'] for s in xdci.sections+family.sections),(symbol,raw)
print('Verified',len(targets),'AppleUSBXDCI binding targets')
import plistlib
sys.path.insert(0,'upstream/kits/XnuPrelink')
from kc_image import Image
data=kernel.read_bytes()
seg=next(s for s in Image(data).segments if s['name']=='__PRELINK_INFO')
entries=plistlib.loads(data[seg['fileoff']:seg['fileoff']+seg['filesize']].split(b'\0',1)[0])['_PrelinkInfoDictionary']
bundles={e['CFBundleIdentifier']:e for e in entries}
family=bundles['com.apple.iokit.IOUSBDeviceFamily']['IOKitPersonalities']['Configuration-standardBringup']
assert family['IOProviderClass']=='IOUSBDeviceController' and family['IOPropertyMatch']=={'ConfigurationType':'standardBringup'}
mux=bundles['com.apple.driver.AppleUSBDeviceMux']['IOKitPersonalities']['Apple USB Device Multiplexor']
assert mux['IOPropertyMatch']['USBDeviceFunction'] in family['DeviceDescription']['ConfigurationDescriptors'][0]['Interfaces']
assert mux['IOProviderClass']=='IOUSBDeviceInterface'
print('D243 configurator and mux match entries verified in kernel')
