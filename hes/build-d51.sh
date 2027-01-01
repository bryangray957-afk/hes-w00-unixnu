#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/.."
umask 077
export PATH="$PWD/private/bin:/opt/homebrew/opt/llvm/bin:$PATH"
mkdir -p private/d51-work
cp -pR private/d45-work/{root.dmg,stage,trust.bin,job.plist} private/d51-work/
bash hes/build-kernel.sh
private/shim-test/bin/python hes/scripts/test-reset-d49.py
bash hes/prelink-d51.sh
private/shim-test/bin/python hes/scripts/test-reset-d49.py private/d51-work/kernel.macho
python3.14 hes/scripts/verify-hes-aes.py private/d51-work/kernel.macho
bash hes/volume-d51.sh
HES_D51=1 HES_UFS_D47=1 bash hes/build-uefi.sh
HES_PACK_REV=51 bash hes/pack-d46.sh
private/shim-test/bin/python hes/scripts/test-shim-d51.py
private/shim-test/bin/python hes/scripts/test-d51.py
python3.14 hes/scripts/test-d49-text.py
python3.14 hes/scripts/test-d50-stack.py
python3.14 hes/scripts/test-d51-lockdown.py
python3.14 upstream/drivers/DarwinBoot/Test/test-kernel-parser.py private/d51-work/kernel.macho
(cd private/hes-d51 && shasum -a 256 -c SHA256SUMS)
