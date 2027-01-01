#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/.."
umask 077
export PATH="$PWD/private/bin:/opt/homebrew/opt/llvm/bin:$PATH"
mkdir -p private/d54-work
cp -pR private/d45-work/{root.dmg,stage,trust.bin,job.plist} private/d54-work/
bash hes/build-kernel.sh
private/shim-test/bin/python hes/scripts/test-reset-d49.py
bash hes/prelink-d54.sh
private/shim-test/bin/python hes/scripts/test-reset-d49.py private/d54-work/kernel.macho
python3.14 hes/scripts/verify-hes-aes.py private/d54-work/kernel.macho
bash hes/volume-d54.sh
HES_D54=1 HES_UFS_D47=1 bash hes/build-uefi.sh
HES_PACK_REV=54 bash hes/pack-d46.sh
private/shim-test/bin/python hes/scripts/test-shim-d54.py
private/shim-test/bin/python hes/scripts/test-d54.py
python3.14 hes/scripts/test-d52-text.py
python3.14 hes/scripts/test-d53-report.py
python3.14 hes/scripts/test-d54-signatures.py
python3.14 hes/scripts/test-d50-stack.py
python3.14 hes/scripts/test-d54-lockdown.py
python3.14 upstream/drivers/DarwinBoot/Test/test-kernel-parser.py private/d54-work/kernel.macho
(cd private/hes-d54 && shasum -a 256 -c SHA256SUMS)
