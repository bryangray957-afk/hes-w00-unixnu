#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/.."
umask 077
export PATH="$PWD/private/bin:/opt/homebrew/opt/llvm/bin:$PATH"
export HES_REV=108 HES_D108=1
w=private/d108-work
mkdir -p "$w"
for t in card ufs107 smmu108; do
 xcrun clang++ -std=c++17 -fsanitize=address,undefined hes/display/test-$t.cpp -o "$w/test-$t"
 "$w/test-$t"
done
(cd private/hes-d107 && shasum -a256 -c SHA256SUMS)
cp -pR private/d104-work/{root.dmg,trust.bin,stage,job.plist} "$w/"
if [[ "${HES_KERNEL_READY:-0}" != 1 ]]; then bash hes/build-kernel.sh; fi
bash hes/prelink-d108.sh
python3.14 hes/display/verify.py "$w"
private/shim-test/bin/python hes/scripts/test-reset-d49.py "$w/kernel.macho"
python3.14 hes/scripts/verify-hes-aes.py "$w/kernel.macho"
grep -aq 'HES D108 SID60' "$w/kernel.macho"
bash hes/volume-d88.sh
HES_UFS_D47=1 bash hes/build-uefi.sh
HES_PACK_REV=108 bash hes/pack-d46.sh
private/shim-test/bin/python hes/scripts/test-shim-d88.py
private/shim-test/bin/python hes/scripts/test-d88.py
python3.14 hes/scripts/test-pmic-d99.py
(cd private/hes-d108 && shasum -a 256 -c SHA256SUMS)
