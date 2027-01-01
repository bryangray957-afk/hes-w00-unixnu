#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/.."
umask 077
export PATH="$PWD/private/bin:/opt/homebrew/opt/llvm/bin:$PATH"
bash hes/build-kernel.sh
bash hes/prelink-d33.sh
python3.14 hes/scripts/verify-hes-aes.py private/d33-work/kernel.macho
bash hes/volume-d33.sh
bash hes/build-uefi.sh
bash hes/pack-d33.sh
private/shim-test/bin/python hes/scripts/test-shim.py
private/shim-test/bin/python hes/scripts/test-d33.py
python3.14 hes/scripts/test-d33-text.py
python3.14 upstream/drivers/DarwinBoot/Test/test-kernel-parser.py private/d33-work/kernel.macho
(cd private/hes-d33 && shasum -a 256 -c SHA256SUMS)
sdk=private/silicium/Platforms/Honor/hesPkg/HesLzma/Sdk/C
/usr/bin/clang -O2 -I"$sdk" hes/scripts/test-hes-lzma.c "$sdk/LzmaDec.c" -o private/d33-work/check-sdk
private/d33-work/check-sdk private/hes-d33/packed.pad private/hes-d33/decoded.img
cmp private/hes-d24/shim.bin private/hes-d33/shim.bin
cmp -n 8192 private/hes-d24/hes-w00-d24-debug-v4.img private/hes-d33/hes-w00-d33-debug-v4.img
