#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/.."
umask 077
export PATH="$PWD/private/bin:/opt/homebrew/opt/llvm/bin:$PATH"
mkdir -p private/d73-work
bash hes/root-d73.sh
(cd private && shasum -a256 -c d70-work/evidence/SHA256SUMS)
cp private/d70-work/{kernel.macho,kernel.json} private/d73-work/
bash hes/volume-d73.sh
HES_D73=1 HES_UFS_D47=1 bash hes/build-uefi.sh
HES_PACK_REV=73 bash hes/pack-d46.sh
private/shim-test/bin/python hes/scripts/test-shim-d73.py
private/shim-test/bin/python hes/scripts/test-d73.py
python3.14 hes/scripts/test-d60-text.py
python3.14 hes/scripts/test-d64-terminal.py
python3.14 hes/scripts/test-d60-probe.py
python3.14 hes/scripts/test-d58-report.py
python3.14 hes/scripts/test-d58-copy.py
python3.14 hes/scripts/test-d59-query.py
python3.14 hes/scripts/test-d73-signatures.py
python3.14 hes/scripts/test-d50-stack.py
python3.14 upstream/drivers/DarwinBoot/Test/test-kernel-parser.py private/d73-work/kernel.macho
(cd private/hes-d73 && shasum -a 256 -c SHA256SUMS)
