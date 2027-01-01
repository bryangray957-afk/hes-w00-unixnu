#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/.."
umask 077
export PATH="$PWD/private/bin:/opt/homebrew/opt/llvm/bin:$PATH"
mkdir -p private/d45-work
cp -pR private/d44-work/{root.dmg,stage,trust.bin,job.plist,kernel.json,kernel.macho} private/d45-work/
cmp private/d44-work/kernel.macho private/d45-work/kernel.macho
python3.14 hes/scripts/verify-hes-aes.py private/d45-work/kernel.macho
bash hes/volume-d45.sh
bash hes/build-uefi.sh
bash hes/pack-d45.sh
private/shim-test/bin/python hes/scripts/test-shim-d45.py
private/shim-test/bin/python hes/scripts/test-d45.py
python3.14 hes/scripts/test-d44-text.py
python3.14 upstream/drivers/DarwinBoot/Test/test-kernel-parser.py private/d45-work/kernel.macho
(cd private/hes-d45 && shasum -a 256 -c SHA256SUMS)
sdk=private/silicium/Platforms/Honor/hesPkg/HesLzma/Sdk/C
/usr/bin/clang -O2 -I"$sdk" hes/scripts/test-hes-lzma.c "$sdk/LzmaDec.c" -o private/d45-work/check-sdk
private/d45-work/check-sdk private/hes-d45/packed.pad private/hes-d45/decoded.img
cmp private/hes-d24/shim.bin private/hes-d45/shim.bin
cmp -n 8192 private/hes-d24/hes-w00-d24-debug-v4.img private/hes-d45/hes-w00-d45-debug-v4.img
