#!/bin/bash
set -eu
cd "$(dirname "$0")/../upstream"
export PATH="$PWD/../private/bin:/opt/homebrew/opt/llvm/bin:$PATH"
w="$PWD/../private/d36-work"
mkdir -p "$w"
cp "$w/root.dmg" "$w/root.img"
export UNIXNU_UNIQUE_CHIP_ID=$(<../private/hes-d15/platform-seed)
python3.14 ../hes/scripts/hes-d36-manifest.py
python3.14 unixnu payload --trust-cache "$w/trust.bin" --data-ramdisk "$w/root.img" -D "$w/hes" --kernel "$w/kernel.macho"
PYTHONPATH=../hes/scripts:scripts python3.14 - "$w" <<'PY'
import hes_lzma as ramdisk
import sys,pathlib
w=pathlib.Path(sys.argv[1])
src=next(pathlib.Path('out/hes').glob('*/*/payload/payload.img'))
ramdisk.encode(src,w/'packed')
print('packed bytes',(w/'packed').stat().st_size)
PY
