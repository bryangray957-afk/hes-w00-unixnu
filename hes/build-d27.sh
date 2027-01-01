#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/.."
umask 077
export PATH="$PWD/private/bin:/opt/homebrew/opt/llvm/bin:$PATH"
bash hes/build-kernel.sh
bash hes/prelink-d27.sh
bash hes/volume-d27.sh
bash hes/build-uefi.sh
bash hes/pack-d27.sh
private/shim-test/bin/python hes/scripts/test-shim.py
private/shim-test/bin/python hes/scripts/test-d27.py
python3.14 hes/scripts/test-d27-text.py
python3.14 upstream/drivers/DarwinBoot/Test/test-kernel-parser.py private/d27-work/kernel.macho
(cd private/hes-d27 && shasum -a 256 -c SHA256SUMS)
sdk=private/silicium/Platforms/Honor/hesPkg/HesLzma/Sdk/C
/usr/bin/clang -O2 -I"$sdk" hes/scripts/test-hes-lzma.c "$sdk/LzmaDec.c" -o private/d27-work/check-sdk
private/d27-work/check-sdk private/hes-d27/packed.pad private/hes-d27/decoded.img
cmp private/hes-d24/shim.bin private/hes-d27/shim.bin
cmp -n 8192 private/hes-d24/hes-w00-d24-debug-v4.img private/hes-d27/hes-w00-d27-debug-v4.img
