"""Resolve a diagnostic call site against the exact D243 kernel collection."""
import json,sys
from pathlib import Path
sys.path.insert(0,'upstream/kits/XnuPrelink')
from kc_image import Image
work=Path(sys.argv[1])
data=(work/'kernel.macho').read_bytes()
kc=Image(data)
kernel=Image(data,kc.entries['com.apple.kernel'][1])
anchor,=[a for a,n in kernel.symbols().items() if '_hes_caller243' in n]
def resolve(delta):
    pc=anchor+((delta+2**31)%2**32-2**31)
    if pc%4:raise ValueError("unaligned call site")
    for name,entry in kc.entries.items():
        img=Image(data,entry[1])
        for sec in img.sections:
            start=sec['va']
            if sec['name']!='__text' or not start<=pc<start+sec['size']:continue
            symbols=img.symbols()
            near=max((a for a in symbols if start<=a<=pc),default=None)
            return dict(module=name,section_offset=hex(pc-start),
                        nearest=symbols[near] if near else [],offset=hex(pc-near) if near else None)
    raise ValueError("call site outside known text sections")
if len(sys.argv)==2:
    for module in ('com.apple.kernel','com.apple.driver.AppleUSBXDCI','com.apple.iokit.IOUSBDeviceFamily'):
        img=Image(data,kc.entries[module][1])
        text=next(s for s in img.sections if s['name']=='__text')
        assert resolve((text['va']+4-anchor)&0xffffffff)['module']==module
    print("D243 kernel and two USB module lookups passed")
else:
    delta=json.loads(Path(sys.argv[2]).read_text())['removal_call_delta']
    if not delta:sys.exit("No matching call observed")
    print(json.dumps(resolve(delta)))
