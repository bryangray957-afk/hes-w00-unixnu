#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/.."
umask 077
export PATH="$PWD/private/bin:/opt/homebrew/opt/llvm/bin:$PATH"
mkdir -p private/d37-work
bash hes/build-kernel.sh
bash hes/prelink-d37.sh
cp -a private/d33-work/root.dmg private/d37-work/
cp -a private/d33-work/stage/. private/d37-work/stage/
python3.14 hes/scripts/hes-restore-trust.py private/d37-work
python3.14 hes/scripts/verify-hes-aes.py private/d37-work/kernel.macho
bash hes/volume-d37.sh
bash hes/build-uefi.sh
bash hes/pack-d37.sh
private/shim-test/bin/python hes/scripts/test-shim.py
private/shim-test/bin/python hes/scripts/test-d37.py
python3.14 hes/scripts/test-d33-text.py
python3.14 upstream/drivers/DarwinBoot/Test/test-kernel-parser.py private/d37-work/kernel.macho
(cd private/hes-d37 && shasum -a 256 -c SHA256SUMS)
sdk=private/silicium/Platforms/Honor/hesPkg/HesLzma/Sdk/C
/usr/bin/clang -O2 -I"$sdk" hes/scripts/test-hes-lzma.c "$sdk/LzmaDec.c" -o private/d37-work/check-sdk
private/d37-work/check-sdk private/hes-d37/packed.pad private/hes-d37/decoded.img
cmp private/hes-d24/shim.bin private/hes-d37/shim.bin
cmp -n 8192 private/hes-d24/hes-w00-d24-debug-v4.img private/hes-d37/hes-w00-d37-debug-v4.img
