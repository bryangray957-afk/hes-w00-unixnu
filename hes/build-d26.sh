#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/.."
umask 077
export PATH="$PWD/private/bin:/opt/homebrew/opt/llvm/bin:$PATH"
bash hes/volume-d26.sh
bash hes/build-uefi.sh
bash hes/pack-d26.sh
private/shim-test/bin/python hes/scripts/test-shim.py
private/shim-test/bin/python hes/scripts/test-d26.py
python3.14 hes/scripts/test-d10-text.py
python3.14 upstream/drivers/DarwinBoot/Test/test-kernel-parser.py private/d26-work/kernel.macho
(cd private/hes-d26 && shasum -a 256 -c SHA256SUMS)
sdk=private/silicium/Platforms/Honor/hesPkg/HesLzma/Sdk/C
/usr/bin/clang -O2 -I"$sdk" hes/scripts/test-hes-lzma.c "$sdk/LzmaDec.c" -o private/d26-work/check-sdk
private/d26-work/check-sdk private/hes-d26/packed.pad private/hes-d26/decoded.img
cmp private/hes-d24/shim.bin private/hes-d26/shim.bin
cmp -n 8192 private/hes-d24/hes-w00-d24-debug-v4.img private/hes-d26/hes-w00-d26-debug-v4.img
