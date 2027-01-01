#!/bin/bash
set -eu
cd "$(dirname "$0")/../upstream"
export PATH="$PWD/../private/bin:/opt/homebrew/opt/llvm/bin:$PATH"
w="$PWD/../private/d23-work"
mkdir -p "$w"
cp ../private/d22-work/root.img ../private/d22-work/pid1 "$w/"
export UNIXNU_UNIQUE_CHIP_ID=$(<../private/hes-d15/platform-seed)
python3.14 unixnu payload --data-ramdisk "$w/root.img" -D ../hes --kernel "$w/kernel.macho"
PYTHONPATH=scripts python3.14 - "$w" <<'PY'
from unixnu import ramdisk
import sys,pathlib
w=pathlib.Path(sys.argv[1])
src=next(pathlib.Path('out/hes').glob('*/*/payload/payload.img'))
ramdisk.encode(src,w/'packed')
print('packed bytes',(w/'packed').stat().st_size)
PY
