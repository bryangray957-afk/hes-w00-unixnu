#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/.."
umask 077
export PATH="$PWD/private/bin:/opt/homebrew/opt/llvm/bin:$PATH"
export HES_REV=116 HES_D110=1 HES_D111=1 HES_D112=1
w=private/d116-work
mkdir -p "$w"
clang -fsanitize=address,undefined hes/scripts/test-route-d110.c -o "$w/test-route"
"$w/test-route" > "$w/host.log"
[[ "$(awk '/D110 FW/ {print $3}' "$w/host.log" | paste -sd, -)" == S4,S8,S6,S9,S1 ]]
(cd private/hes-d115 && shasum -a256 -c SHA256SUMS)
cp -pR private/d115-work/{kernel.macho,kernel.json,kernel.map.json,root.dmg,trust.bin,stage,job.plist} "$w/"
bash hes/volume-d88.sh
cmp "$w/ram-manifest.json" private/d115-work/ram-manifest.json
HES_REV=113 HES_D115=1 HES_D116=1 HES_UFS_D47=1 bash hes/build-uefi.sh
python3.14 hes/scripts/test-route-d111.py
python3.14 hes/scripts/test-route-d113.py
grep -aq 'D111 ENTRY S' private/silicium/Build/hesPkg/DEBUG_CLANGPDB/AARCH64/hesPkg/DarwinBoot/DarwinBoot/OUTPUT/DarwinBoot.efi
python3.14 hes/scripts/test-map116.py
HES_PACK_REV=116 bash hes/pack-d46.sh
private/shim-test/bin/python hes/scripts/test-shim-d88.py
private/shim-test/bin/python hes/scripts/test-d88.py
python3.14 hes/scripts/test-pmic-d99.py
(cd private/hes-d116 && shasum -a256 -c SHA256SUMS)
