#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/.."
umask 077
export PATH="$PWD/private/bin:/opt/homebrew/opt/llvm/bin:$PATH"
python3.14 hes/scripts/test-ufs-d46.py
HES_UFS_D46=1 bash hes/build-uefi.sh
bash hes/pack-d46.sh
cmp private/hes-d{45,46}/packed.pad
cmp private/hes-d{45,46}/shim.bin
(cd private/hes-d46 && shasum -a 256 -c SHA256SUMS)
