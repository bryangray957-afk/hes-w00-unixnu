#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/.."
umask 077
export PATH="$PWD/private/bin:/opt/homebrew/opt/llvm/bin:$PATH"
mkdir -p private/d44-work
cp -pR private/d43-work/{root.dmg,stage,trust.bin,job.plist} private/d44-work/
python3.14 hes/scripts/catalog-d44.py
bash hes/build-kernel.sh
bash hes/prelink-d44.sh
python3.14 hes/scripts/hes-restore-d44.py private/d44-work
python3.14 hes/scripts/verify-hes-aes.py private/d44-work/kernel.macho
bash hes/volume-d44.sh
bash hes/build-uefi.sh
bash hes/pack-d44.sh
private/shim-test/bin/python hes/scripts/test-shim-d44.py
private/shim-test/bin/python hes/scripts/test-d44.py
python3.14 hes/scripts/test-d44-text.py
python3.14 upstream/drivers/DarwinBoot/Test/test-kernel-parser.py private/d44-work/kernel.macho
(cd private/hes-d44 && shasum -a 256 -c SHA256SUMS)
sdk=private/silicium/Platforms/Honor/hesPkg/HesLzma/Sdk/C
/usr/bin/clang -O2 -I"$sdk" hes/scripts/test-hes-lzma.c "$sdk/LzmaDec.c" -o private/d44-work/check-sdk
private/d44-work/check-sdk private/hes-d44/packed.pad private/hes-d44/decoded.img
cmp private/hes-d24/shim.bin private/hes-d44/shim.bin
cmp -n 8192 private/hes-d24/hes-w00-d24-debug-v4.img private/hes-d44/hes-w00-d44-debug-v4.img
