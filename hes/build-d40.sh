#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/.."
umask 077
export PATH="$PWD/private/bin:/opt/homebrew/opt/llvm/bin:$PATH"
mkdir -p private/d40-work
bash hes/build-kernel.sh
bash hes/prelink-d40.sh
python3.14 hes/scripts/hes-restore-d38.py private/d40-work
python3.14 hes/scripts/verify-hes-aes.py private/d40-work/kernel.macho
bash hes/volume-d40.sh
bash hes/build-uefi.sh
bash hes/pack-d40.sh
private/shim-test/bin/python hes/scripts/test-shim.py
private/shim-test/bin/python hes/scripts/test-d40.py
python3.14 hes/scripts/test-d40-text.py
python3.14 upstream/drivers/DarwinBoot/Test/test-kernel-parser.py private/d40-work/kernel.macho
(cd private/hes-d40 && shasum -a 256 -c SHA256SUMS)
sdk=private/silicium/Platforms/Honor/hesPkg/HesLzma/Sdk/C
/usr/bin/clang -O2 -I"$sdk" hes/scripts/test-hes-lzma.c "$sdk/LzmaDec.c" -o private/d40-work/check-sdk
private/d40-work/check-sdk private/hes-d40/packed.pad private/hes-d40/decoded.img
cmp private/hes-d24/shim.bin private/hes-d40/shim.bin
cmp -n 8192 private/hes-d24/hes-w00-d24-debug-v4.img private/hes-d40/hes-w00-d40-debug-v4.img
