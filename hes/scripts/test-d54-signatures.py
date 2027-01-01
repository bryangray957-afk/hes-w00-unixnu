"""Match D54 diagnostic CDHash prefixes to signed Mach-O files on the RAM disk."""
from pathlib import Path
import re, struct, subprocess

work = Path('private/d54-work')
disk = (work / 'root.img').read_bytes()
known = {}
for name in ['sbin/launchd','usr/libexec/xpcproxy','usr/libexec/rc.temporaryDataVolume','bin/echo']:
    path = work / 'stage' / name
    data = path.read_bytes()
    assert data in disk and data[:4] == bytes.fromhex('cffaedfe')
    subprocess.run(['codesign','--verify',path],check=True)
    info = subprocess.check_output(['codesign','-dvvv',path],stderr=subprocess.STDOUT,text=True)
    prefix = re.search(r'^CDHash=([0-9a-f]{12})',info,re.M)[1].upper()
    assert prefix not in known
    known[prefix] = name
    pos = 32
    for _ in range(struct.unpack_from('<I',data,16)[0]):
        cmd, size = struct.unpack_from('<II',data,pos)
        if cmd == 0x1d:
            offset, length = struct.unpack_from('<II',data,pos+8)
            break
        pos += size
    else:
        raise ValueError(name)
    blob = data[offset:offset+length]
    magic, total, count = struct.unpack_from('>III',blob)
    assert magic == 0xfade0cc0 and total <= len(blob)
    sizes = {}
    for i in range(count):
        slot, start = struct.unpack_from('>II',blob,12+8*i)
        size = struct.unpack_from('>I',blob,start+4)[0]
        assert start+size <= total
        sizes[slot] = size
    print(f'{prefix} XML {sizes.get(5,0)} DER {sizes.get(7,0)} {name}')
