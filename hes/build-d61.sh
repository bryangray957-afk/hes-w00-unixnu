#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/.."
umask 077
export PATH="$PWD/private/bin:/opt/homebrew/opt/llvm/bin:$PATH"
mkdir -p private/d61-work
bash hes/root-d61.sh
bash hes/build-kernel.sh
private/shim-test/bin/python hes/scripts/test-reset-d49.py
bash hes/prelink-d61.sh
private/shim-test/bin/python hes/scripts/test-reset-d49.py private/d61-work/kernel.macho
python3.14 hes/scripts/verify-hes-aes.py private/d61-work/kernel.macho
bash hes/volume-d61.sh
HES_D61=1 HES_UFS_D47=1 bash hes/build-uefi.sh
HES_PACK_REV=61 bash hes/pack-d46.sh
private/shim-test/bin/python hes/scripts/test-shim-d61.py
private/shim-test/bin/python hes/scripts/test-d61.py
python3.14 hes/scripts/test-d60-text.py
python3.14 hes/scripts/test-d60-probe.py
python3.14 hes/scripts/test-d61-shell.py
python3.14 hes/scripts/test-d58-report.py
python3.14 hes/scripts/test-d58-copy.py
python3.14 hes/scripts/test-d59-query.py
python3.14 hes/scripts/test-d61-signatures.py
python3.14 hes/scripts/test-d50-stack.py
python3.14 hes/scripts/test-d61-lockdown.py
python3.14 upstream/drivers/DarwinBoot/Test/test-kernel-parser.py private/d61-work/kernel.macho
(cd private/hes-d61 && shasum -a 256 -c SHA256SUMS)
