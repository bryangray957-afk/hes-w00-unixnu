#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/.."
umask 077
export PATH="$PWD/private/bin:/opt/homebrew/opt/llvm/bin:$PATH"
mkdir -p private/d43-work
bash hes/root-d43.sh
bash hes/build-kernel.sh
bash hes/prelink-d43.sh
python3.14 hes/scripts/hes-restore-d43.py private/d43-work
python3.14 hes/scripts/verify-hes-aes.py private/d43-work/kernel.macho
bash hes/volume-d43.sh
bash hes/build-uefi.sh
bash hes/pack-d43.sh
private/shim-test/bin/python hes/scripts/test-shim-d43.py
private/shim-test/bin/python hes/scripts/test-d43.py
python3.14 hes/scripts/test-d43-text.py
python3.14 upstream/drivers/DarwinBoot/Test/test-kernel-parser.py private/d43-work/kernel.macho
(cd private/hes-d43 && shasum -a 256 -c SHA256SUMS)
sdk=private/silicium/Platforms/Honor/hesPkg/HesLzma/Sdk/C
/usr/bin/clang -O2 -I"$sdk" hes/scripts/test-hes-lzma.c "$sdk/LzmaDec.c" -o private/d43-work/check-sdk
private/d43-work/check-sdk private/hes-d43/packed.pad private/hes-d43/decoded.img
cmp private/hes-d24/shim.bin private/hes-d43/shim.bin
cmp -n 8192 private/hes-d24/hes-w00-d24-debug-v4.img private/hes-d43/hes-w00-d43-debug-v4.img
