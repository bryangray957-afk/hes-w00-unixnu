#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/.."
export PATH="/opt/homebrew/opt/llvm/bin:$PATH"
out=private/hes-d11
mkdir -p "$out"
fw=private/silicium/Build/hesPkg/DEBUG_CLANGPDB/FV
work=upstream/out/hes/macos-27.3-26C5035r/hes_macos
clang --target=aarch64-none-elf -c hes/scripts/hes-shim.S -o "$out/shim.o"
ld.lld --image-base=0 -Ttext=0 --oformat=binary "$out/shim.o" -o "$out/shim.bin"
cat "$out/shim.bin" "$fw/SILICIUM_UEFI.fd" "$work/payload/payload.img" > "$out/Image"
python3.14 private/silicium/Resources/Scripts/mkbootimg.py --header_version 4 --kernel "$out/Image" --output "$out/candidate.tmp"
python3.14 - "$out" "$fw" "$work" <<'PY'
import sys,struct,subprocess,hashlib
from pathlib import Path
o,f,w=map(Path,sys.argv[1:])
b=(o/'candidate.tmp').read_bytes()
assert b[1580:1584]==(4096).to_bytes(4,"little") and b[-4096:]==bytes(4096)
b=b[:1580]+bytes(4)+b[1584:-4096]
(o/"candidate.tmp").write_bytes(b)
assert b[:8]==b'ANDROID!' and len(b)==0x2702000 and len(b)<(Path('private/boot-input/boot_a.img').stat().st_size)
assert struct.unpack_from('<4I',b,8)==(0x2701000,0,0,1584)
assert struct.unpack_from('<I',b,40)==(4,) and b[4152:4156]==b'ARMd'
assert b[4096:]==(o/'Image').read_bytes()
assert b[8192:0x302000]==(f/'SILICIUM_UEFI.fd').read_bytes()
assert b[0x302000:]==(w/'payload/payload.img').read_bytes()
fat=b[0x302000:]
bps,spc,reserved,copies=struct.unpack_from('<HBHB',fat,11)
sectors,spf=struct.unpack_from('<II',fat,32)
assert bps==512 and sectors*bps==len(fat) and spc and not spc&(spc-1)
assert fat[510:512]==b'\x55\xaa' and fat[22:24]==bytes(2) and copies and spf
clusters=(sectors-reserved-copies*spf)//spc
assert clusters>=0xfff5 and (clusters+2)*4<=spf*bps,clusters
print('FAT32 clusters',clusters)
for guid in ['1B64AF87','75CA63AD','9B665204','29B950CF','DCFD1E6D','6B38F7B4']:
 assert guid in (f/'FVMAIN.Fv.txt').read_text().upper(),guid
def get(path):return subprocess.check_output(['mtype','-i',str(o/'candidate.tmp')+'@@3153920','::EFI/UniXNU/'+path])
assert get('Payloads/kernel.macho')==(w/'kernel/kernel.macho').read_bytes()
subprocess.run([sys.executable,"hes/scripts/verify-post.py",str(w/"kernel/kernel.macho")],check=True)
assert b'HONOR HES-W00' in get('unixnu.toml')
name='hes-w00-d11-debug-v4.img'
(o/'candidate.tmp').replace(o/name)
(o/'SHA256SUMS').write_text(hashlib.sha256(b).hexdigest()+'  '+name+'\n')
print(len(b),hashlib.sha256(b).hexdigest())
PY
