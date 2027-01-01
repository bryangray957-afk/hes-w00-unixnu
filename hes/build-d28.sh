#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/.."
umask 077
export PATH="$PWD/private/bin:/opt/homebrew/opt/llvm/bin:$PATH"
bash hes/build-kernel.sh
bash hes/prelink-d28.sh
bash hes/volume-d28.sh
bash hes/build-uefi.sh
bash hes/pack-d28.sh
private/shim-test/bin/python hes/scripts/test-shim.py
private/shim-test/bin/python hes/scripts/test-d28.py
python3.14 hes/scripts/test-d28-text.py
python3.14 upstream/drivers/DarwinBoot/Test/test-kernel-parser.py private/d28-work/kernel.macho
(cd private/hes-d28 && shasum -a 256 -c SHA256SUMS)
sdk=private/silicium/Platforms/Honor/hesPkg/HesLzma/Sdk/C
/usr/bin/clang -O2 -I"$sdk" hes/scripts/test-hes-lzma.c "$sdk/LzmaDec.c" -o private/d28-work/check-sdk
private/d28-work/check-sdk private/hes-d28/packed.pad private/hes-d28/decoded.img
cmp private/hes-d24/shim.bin private/hes-d28/shim.bin
cmp -n 8192 private/hes-d24/hes-w00-d24-debug-v4.img private/hes-d28/hes-w00-d28-debug-v4.img
