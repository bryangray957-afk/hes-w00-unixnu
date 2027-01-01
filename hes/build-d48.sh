#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/.."
umask 077
export PATH="$PWD/private/bin:/opt/homebrew/opt/llvm/bin:$PATH"
mkdir -p private/d48-work
cp -pR private/d45-work/{root.dmg,stage,trust.bin,job.plist} private/d48-work/
bash hes/build-kernel.sh
private/shim-test/bin/python hes/scripts/test-reset-d48.py
bash hes/prelink-d48.sh
private/shim-test/bin/python hes/scripts/test-reset-d48.py private/d48-work/kernel.macho
python3.14 hes/scripts/verify-hes-aes.py private/d48-work/kernel.macho
bash hes/volume-d48.sh
HES_D48=1 HES_UFS_D47=1 bash hes/build-uefi.sh
HES_PACK_REV=48 bash hes/pack-d46.sh
private/shim-test/bin/python hes/scripts/test-shim-d48.py
private/shim-test/bin/python hes/scripts/test-d48.py
python3.14 hes/scripts/test-d44-text.py
python3.14 upstream/drivers/DarwinBoot/Test/test-kernel-parser.py private/d48-work/kernel.macho
(cd private/hes-d48 && shasum -a 256 -c SHA256SUMS)
