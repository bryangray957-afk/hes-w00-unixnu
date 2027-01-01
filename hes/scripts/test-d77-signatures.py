"""Match D61 diagnostic CDHash prefixes to signed Mach-O files on the RAM disk."""
from pathlib import Path
import re, struct, subprocess, plistlib, zlib, sys

work = Path(sys.argv[1] if len(sys.argv)>1 else 'private/d77-work')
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
    parts = {}
    sizes = {}
    for i in range(count):
        slot, start = struct.unpack_from('>II',blob,12+8*i)
        size = struct.unpack_from('>I',blob,start+4)[0]
        assert start+size <= total
        sizes[slot] = size
        parts[slot] = blob[start:start+size]
    print(f'{prefix} XML {sizes.get(5,0)} DER {sizes.get(7,0)} {name}')

    if name == 'usr/libexec/xpcproxy':
        xml = plistlib.loads(parts[5][8:])
        parsed = subprocess.check_output(['openssl','asn1parse','-inform','DER'],input=parts[7][8:]).decode()
        pairs = re.findall(r'UTF8STRING\s*:(.+)\n[^\n]*BOOLEAN\s*:(\d+)',parsed)
        assert len(pairs)==len(xml)==8 and all(v is True for v in xml.values())
        assert {k:int(v)!=0 for k,v in pairs} == xml
        print(f'D56 CD {prefix} XML {zlib.adler32(parts[5]):08X} DER {zlib.adler32(parts[7]):08X}')
