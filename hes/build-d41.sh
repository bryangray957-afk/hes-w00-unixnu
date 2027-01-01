#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/.."
umask 077
export PATH="$PWD/private/bin:/opt/homebrew/opt/llvm/bin:$PATH"
mkdir -p private/d41-work
bash hes/build-kernel.sh
bash hes/prelink-d41.sh
python3.14 hes/scripts/hes-restore-d38.py private/d41-work
python3.14 hes/scripts/verify-hes-aes.py private/d41-work/kernel.macho
bash hes/volume-d41.sh
bash hes/build-uefi.sh
bash hes/pack-d41.sh
private/shim-test/bin/python hes/scripts/test-shim.py
private/shim-test/bin/python hes/scripts/test-d41.py
python3.14 hes/scripts/test-d40-text.py
python3.14 upstream/drivers/DarwinBoot/Test/test-kernel-parser.py private/d41-work/kernel.macho
(cd private/hes-d41 && shasum -a 256 -c SHA256SUMS)
sdk=private/silicium/Platforms/Honor/hesPkg/HesLzma/Sdk/C
/usr/bin/clang -O2 -I"$sdk" hes/scripts/test-hes-lzma.c "$sdk/LzmaDec.c" -o private/d41-work/check-sdk
private/d41-work/check-sdk private/hes-d41/packed.pad private/hes-d41/decoded.img
cmp private/hes-d24/shim.bin private/hes-d41/shim.bin
cmp -n 8192 private/hes-d24/hes-w00-d24-debug-v4.img private/hes-d41/hes-w00-d41-debug-v4.img
