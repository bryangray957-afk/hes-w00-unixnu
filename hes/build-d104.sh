#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/.."
umask 077
export PATH="$PWD/private/bin:/opt/homebrew/opt/llvm/bin:$PATH"
mkdir -p private/d104-work
xcrun clang++ -std=c++17 hes/display/test-card.cpp -o private/d104-work/test-card
private/d104-work/test-card
(cd private/hes-d103 && shasum -a256 -c SHA256SUMS)
cp -pR private/d103-work/{root.dmg,trust.bin,stage,job.plist} private/d104-work/
bash hes/root-d104.sh
if [[ "${HES_KERNEL_READY:-0}" != 1 ]]; then bash hes/build-kernel.sh; fi
bash hes/prelink-d104.sh
python3.14 hes/display/verify.py private/d104-work
private/shim-test/bin/python hes/scripts/test-reset-d49.py private/d104-work/kernel.macho
python3.14 hes/scripts/verify-hes-aes.py private/d104-work/kernel.macho
grep -aq hes_display private/d104-work/kernel.macho
HES_REV=104 bash hes/volume-d88.sh
HES_D104=1 HES_UFS_D47=1 bash hes/build-uefi.sh
HES_PACK_REV=104 bash hes/pack-d46.sh
export HES_REV=104
private/shim-test/bin/python hes/scripts/test-shim-d88.py
private/shim-test/bin/python hes/scripts/test-d88.py
python3.14 hes/scripts/test-d60-text.py
python3.14 hes/scripts/test-d64-terminal.py
python3.14 hes/scripts/test-d60-probe.py
python3.14 hes/scripts/test-d58-report.py
python3.14 hes/scripts/test-d58-copy.py
python3.14 hes/scripts/test-d59-query.py
python3.14 hes/scripts/test-d87-signatures.py private/d104-work
python3.14 hes/scripts/test-d50-stack.py
python3.14 upstream/drivers/DarwinBoot/Test/test-kernel-parser.py private/d104-work/kernel.macho
(cd private/hes-d104 && shasum -a 256 -c SHA256SUMS)
python3.14 hes/scripts/test-d104-service.py
cmp private/d103-work/trust.bin private/d104-work/trust.bin
private/shim-test/bin/python hes/scripts/test-stock-wdt.py
python3.14 hes/scripts/test-pmic-d99.py
