#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/.."
umask 077
export PATH="$PWD/private/bin:/opt/homebrew/opt/llvm/bin:$PATH"
mkdir -p private/d55-work
cp -pR private/d45-work/{root.dmg,stage,trust.bin,job.plist} private/d55-work/
bash hes/build-kernel.sh
private/shim-test/bin/python hes/scripts/test-reset-d49.py
bash hes/prelink-d55.sh
private/shim-test/bin/python hes/scripts/test-reset-d49.py private/d55-work/kernel.macho
python3.14 hes/scripts/verify-hes-aes.py private/d55-work/kernel.macho
bash hes/volume-d55.sh
HES_D55=1 HES_UFS_D47=1 bash hes/build-uefi.sh
HES_PACK_REV=55 bash hes/pack-d46.sh
private/shim-test/bin/python hes/scripts/test-shim-d55.py
private/shim-test/bin/python hes/scripts/test-d55.py
python3.14 hes/scripts/test-d52-text.py
python3.14 hes/scripts/test-d55-report.py
python3.14 hes/scripts/test-d55-copy.py
python3.14 hes/scripts/test-d55-signatures.py
python3.14 hes/scripts/test-d50-stack.py
python3.14 hes/scripts/test-d55-lockdown.py
python3.14 upstream/drivers/DarwinBoot/Test/test-kernel-parser.py private/d55-work/kernel.macho
(cd private/hes-d55 && shasum -a 256 -c SHA256SUMS)
