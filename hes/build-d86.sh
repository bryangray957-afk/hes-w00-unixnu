#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/.."
umask 077
export PATH="$PWD/private/bin:/opt/homebrew/opt/llvm/bin:$PATH"
mkdir -p private/d86-work
(cd private/hes-d85 && shasum -a256 -c SHA256SUMS)
cp -pR private/d85-work/{kernel.macho,kernel.json,root.dmg,trust.bin,stage,job.plist} private/d86-work/
bash hes/volume-d86.sh
HES_D86=1 HES_UFS_D47=1 bash hes/build-uefi.sh
HES_PACK_REV=86 bash hes/pack-d46.sh
private/shim-test/bin/python hes/scripts/test-shim-d86.py
private/shim-test/bin/python hes/scripts/test-d86.py
python3.14 hes/scripts/test-d60-text.py
python3.14 hes/scripts/test-d64-terminal.py
python3.14 hes/scripts/test-d60-probe.py
python3.14 hes/scripts/test-d58-report.py
python3.14 hes/scripts/test-d58-copy.py
python3.14 hes/scripts/test-d59-query.py
python3.14 hes/scripts/test-d85-signatures.py
python3.14 hes/scripts/test-d50-stack.py
python3.14 upstream/drivers/DarwinBoot/Test/test-kernel-parser.py private/d86-work/kernel.macho
(cd private/hes-d86 && shasum -a 256 -c SHA256SUMS)
cmp private/d85-work/root.img private/d86-work/root.img
