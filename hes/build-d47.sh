#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/.."
umask 077
export PATH="$PWD/private/bin:/opt/homebrew/opt/llvm/bin:$PATH"
python3.14 hes/scripts/test-ufs-d46.py
python3.14 hes/scripts/test-ufs-d47.py
HES_UFS_D47=1 bash hes/build-uefi.sh
HES_PACK_REV=47 bash hes/pack-d46.sh
cmp private/hes-d{46,47}/packed.pad
cmp private/hes-d{46,47}/shim.bin
(cd private/hes-d47 && shasum -a 256 -c SHA256SUMS)
