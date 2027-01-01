#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/.."
umask 077
export PATH="$PWD/private/bin:/opt/homebrew/opt/llvm/bin:$PATH"
mkdir -p private/d100-work
(cd private/hes-d99 && shasum -a256 -c SHA256SUMS)
cp -pR private/d99-work/{kernel.macho,kernel.json,root.dmg,trust.bin,stage,job.plist} private/d100-work/
bash hes/root-d100.sh
HES_REV=100 bash hes/volume-d88.sh
HES_D100=1 HES_UFS_D47=1 bash hes/build-uefi.sh
HES_PACK_REV=100 bash hes/pack-d46.sh
export HES_REV=100
private/shim-test/bin/python hes/scripts/test-shim-d88.py
private/shim-test/bin/python hes/scripts/test-d88.py
python3.14 hes/scripts/test-d60-text.py
python3.14 hes/scripts/test-d64-terminal.py
python3.14 hes/scripts/test-d60-probe.py
python3.14 hes/scripts/test-d58-report.py
python3.14 hes/scripts/test-d58-copy.py
python3.14 hes/scripts/test-d59-query.py
python3.14 hes/scripts/test-d87-signatures.py private/d100-work
python3.14 hes/scripts/test-d50-stack.py
python3.14 upstream/drivers/DarwinBoot/Test/test-kernel-parser.py private/d100-work/kernel.macho
(cd private/hes-d100 && shasum -a 256 -c SHA256SUMS)
cmp private/d99-work/kernel.macho private/d100-work/kernel.macho
cmp private/d99-work/trust.bin private/d100-work/trust.bin
private/shim-test/bin/python hes/scripts/test-stock-wdt.py
python3.14 hes/scripts/test-pmic-d99.py
