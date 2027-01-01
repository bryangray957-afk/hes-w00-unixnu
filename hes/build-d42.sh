#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/.."
umask 077
export PATH="$PWD/private/bin:/opt/homebrew/opt/llvm/bin:$PATH"
mkdir -p private/d42-work
bash hes/build-kernel.sh
bash hes/prelink-d42.sh
python3.14 hes/scripts/hes-restore-d38.py private/d42-work
python3.14 hes/scripts/verify-hes-aes.py private/d42-work/kernel.macho
bash hes/volume-d42.sh
bash hes/build-uefi.sh
bash hes/pack-d42.sh
private/shim-test/bin/python hes/scripts/test-shim-d42.py
private/shim-test/bin/python hes/scripts/test-d42.py
python3.14 hes/scripts/test-d42-text.py
python3.14 upstream/drivers/DarwinBoot/Test/test-kernel-parser.py private/d42-work/kernel.macho
(cd private/hes-d42 && shasum -a 256 -c SHA256SUMS)
sdk=private/silicium/Platforms/Honor/hesPkg/HesLzma/Sdk/C
/usr/bin/clang -O2 -I"$sdk" hes/scripts/test-hes-lzma.c "$sdk/LzmaDec.c" -o private/d42-work/check-sdk
private/d42-work/check-sdk private/hes-d42/packed.pad private/hes-d42/decoded.img
cmp private/hes-d24/shim.bin private/hes-d42/shim.bin
cmp -n 8192 private/hes-d24/hes-w00-d24-debug-v4.img private/hes-d42/hes-w00-d42-debug-v4.img
