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
print('D236 USB bundles and four metaclass definitions verified')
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
assert len(targets)==120 and dict(targets)==previous
obj=subprocess.check_output(['otool','-tvV',str(work/'display/usb/HesXdci.o')],text=True)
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
print('D236 configurator and mux match entries verified in kernel')
