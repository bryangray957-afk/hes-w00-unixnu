#!/bin/bash
set -eu
cd "$(dirname "$0")/../.."
umask 077
out=private/d105-work/plan256
inc=upstream/out/feeds/mu_basecore-8f10084c/MdePkg/Include
(cd "$out" && shasum -a 256 -c SHA256SUMS.edges)
python3 - <<'PY' > "$out/samples.h"
from pathlib import Path
from zlib import crc32
print('static const unsigned samples[][2] = {')
for p in sorted(Path('private/d105-work/plan256').glob('sda-*-lba*.bin')):
    lba=int(p.name.split('lba')[1].split('-')[0])
    b=p.read_bytes()
    for i in ([0,1,2,3,4,5] if lba==0 else [0,1,2,3,511]):
        print('{%d,0x%08xu},'%(lba+i,crc32(b[4096*i:4096*(i+1)])))
print('};')
PY
/opt/homebrew/opt/llvm/bin/clang --target=aarch64-pc-windows-msvc -ffreestanding -fshort-wchar -Os -fno-stack-protector -I"$inc/AArch64" -I"$inc" -include "$out/samples.h" -c hes/system/gpt_probe.c -o "$out/probe.obj"
lld-link /machine:arm64 /subsystem:efi_application /entry:Probe /nodefaultlib /out:"$out/probe.efi" "$out/probe.obj"
file "$out/probe.efi"
