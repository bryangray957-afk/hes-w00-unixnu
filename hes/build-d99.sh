#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/.."
umask 077
export PATH="$PWD/private/bin:/opt/homebrew/opt/llvm/bin:$PATH"
mkdir -p private/d99-work
(cd private/hes-d98 && shasum -a256 -c SHA256SUMS)
cp -pR private/d98-work/{root.dmg,trust.bin,stage,job.plist} private/d99-work/
if [[ "${HES_KERNEL_READY:-0}" != 1 ]]; then bash hes/build-kernel.sh; fi
python3.14 hes/scripts/test-pmic-d99.py
bash hes/prelink-d99.sh
private/shim-test/bin/python hes/scripts/test-reset-d49.py private/d99-work/kernel.macho
python3.14 hes/scripts/verify-hes-aes.py private/d99-work/kernel.macho
HES_REV=99 bash hes/volume-d88.sh
HES_D99=1 HES_UFS_D47=1 bash hes/build-uefi.sh
HES_PACK_REV=99 bash hes/pack-d46.sh
export HES_REV=99
private/shim-test/bin/python hes/scripts/test-shim-d88.py
private/shim-test/bin/python hes/scripts/test-d88.py
python3.14 hes/scripts/test-d60-text.py
python3.14 hes/scripts/test-d64-terminal.py
python3.14 hes/scripts/test-d60-probe.py
python3.14 hes/scripts/test-d58-report.py
python3.14 hes/scripts/test-d58-copy.py
python3.14 hes/scripts/test-d59-query.py
python3.14 hes/scripts/test-d87-signatures.py private/d99-work
python3.14 hes/scripts/test-d50-stack.py
python3.14 upstream/drivers/DarwinBoot/Test/test-kernel-parser.py private/d99-work/kernel.macho
(cd private/hes-d99 && shasum -a 256 -c SHA256SUMS)
cmp private/d98-work/root.img private/d99-work/root.img
cmp private/d98-work/trust.bin private/d99-work/trust.bin
private/shim-test/bin/python hes/scripts/test-stock-wdt.py
