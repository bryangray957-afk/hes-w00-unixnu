#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/.."
umask 077
export PATH="$PWD/private/bin:/opt/homebrew/opt/llvm/bin:$PATH"
bash hes/volume-d25.sh
bash hes/build-uefi.sh
bash hes/pack-d25.sh
private/shim-test/bin/python hes/scripts/test-shim.py
private/shim-test/bin/python hes/scripts/test-d25.py
python3.14 hes/scripts/test-d10-text.py
python3.14 upstream/drivers/DarwinBoot/Test/test-kernel-parser.py private/d25-work/kernel.macho
(cd private/hes-d25 && shasum -a 256 -c SHA256SUMS)
