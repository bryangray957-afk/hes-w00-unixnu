#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/.."
umask 077
export PATH="$PWD/private/bin:/opt/homebrew/opt/llvm/bin:$PATH"
mkdir -p private/d50-work
cp -pR private/d45-work/{root.dmg,stage,trust.bin,job.plist} private/d50-work/
bash hes/build-kernel.sh
private/shim-test/bin/python hes/scripts/test-reset-d49.py
bash hes/prelink-d50.sh
private/shim-test/bin/python hes/scripts/test-reset-d49.py private/d50-work/kernel.macho
python3.14 hes/scripts/verify-hes-aes.py private/d50-work/kernel.macho
bash hes/volume-d50.sh
HES_D50=1 HES_UFS_D47=1 bash hes/build-uefi.sh
HES_PACK_REV=50 bash hes/pack-d46.sh
private/shim-test/bin/python hes/scripts/test-shim-d50.py
private/shim-test/bin/python hes/scripts/test-d50.py
python3.14 hes/scripts/test-d49-text.py
python3.14 hes/scripts/test-d50-stack.py
python3.14 upstream/drivers/DarwinBoot/Test/test-kernel-parser.py private/d50-work/kernel.macho
(cd private/hes-d50 && shasum -a 256 -c SHA256SUMS)
