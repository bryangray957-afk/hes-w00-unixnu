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
for name in ('AppleUSBXDCI','IOUSBHostDevice','QcomDwc3Nub'):
    assert f'__ZN{len(name)}{name}10gMetaClassE' in defined,name
print('D213 USB bundles and three metaclass definitions verified')
print('Excluded USB matching personalities:',[s for s in meta['personalities_dropped'] if 'USB' in s])
