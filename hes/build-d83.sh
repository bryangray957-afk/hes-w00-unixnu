#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/.."
umask 077
export PATH="$PWD/private/bin:/opt/homebrew/opt/llvm/bin:$PATH"
mkdir -p private/d83-work
bash hes/root-d83.sh
(cd private && shasum -a256 -c d70-work/evidence/SHA256SUMS)
bash hes/build-kernel.sh
private/shim-test/bin/python hes/scripts/test-reset-d49.py
bash hes/prelink-d83.sh
private/shim-test/bin/python hes/scripts/test-reset-d49.py private/d83-work/kernel.macho
python3.14 hes/scripts/verify-hes-aes.py private/d83-work/kernel.macho


bash hes/volume-d83.sh
HES_D83=1 HES_UFS_D47=1 bash hes/build-uefi.sh
HES_PACK_REV=83 bash hes/pack-d46.sh
private/shim-test/bin/python hes/scripts/test-shim-d83.py
private/shim-test/bin/python hes/scripts/test-d83.py
python3.14 hes/scripts/test-d60-text.py
python3.14 hes/scripts/test-d64-terminal.py
python3.14 hes/scripts/test-d60-probe.py
python3.14 hes/scripts/test-d58-report.py
python3.14 hes/scripts/test-d58-copy.py
python3.14 hes/scripts/test-d59-query.py
python3.14 hes/scripts/test-d83-signatures.py
python3.14 hes/scripts/test-d50-stack.py
python3.14 upstream/drivers/DarwinBoot/Test/test-kernel-parser.py private/d83-work/kernel.macho
(cd private/hes-d83 && shasum -a 256 -c SHA256SUMS)
