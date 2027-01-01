#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/.."
umask 077
export PATH="$PWD/private/bin:/opt/homebrew/opt/llvm/bin:$PATH"
export HES_REV=243 HES_D114=1
w=private/d243-work
mkdir -p "$w"
bash hes/ufs/test.sh
xcrun clang++ -std=c++17 -Wall -Werror -fsanitize=address,undefined hes/usb/test-setup189.cpp -o "$w/test-setup"
"$w/test-setup"
xcrun clang++ -std=c++17 -Wall -Werror -fsanitize=address,undefined hes/usb/test-trial187.cpp -o "$w/test-trial"
"$w/test-trial"
python3.14 hes/scripts/test-cb159.py
python3.14 hes/scripts/test-high167.py
python3.14 hes/scripts/test-cross167.py
xcrun clang++ -std=c++17 -Wall -Wextra -Werror -fsanitize=address,undefined hes/usb/test-audit157.cpp -o "$w/test-audit"
"$w/test-audit"
xcrun clang++ -std=c++17 -Wall -Wextra -Werror -fsanitize=address,undefined hes/usb/test-event154.cpp -o "$w/test-ring"
"$w/test-ring"
xcrun clang++ -std=c++17 -Wall -Wextra -Werror -fsanitize=address,undefined hes/display/test-report154.cpp -o "$w/test-report"
"$w/test-report" >"$w/report.txt"
for t in reason142 reason143 reason144 reason145 reason146 usb147 usb148 usb149 usb150 usb151 card ufs107 smmu108 bank114 sample114 hold117 check118 pre119 pre120 pre121 pre122 pre124 pre126 nop128 native129 audit130; do
 xcrun clang++ -std=c++17 -fsanitize=address,undefined hes/display/test-$t.cpp -o "$w/test-$t"
 "$w/test-$t"
done
xcrun clang++ -std=c++17 -fsanitize=address,undefined hes/system/test-route109.cpp -o "$w/test-route109"
"$w/test-route109"
(cd private/hes-d242 && shasum -a256 -c SHA256SUMS)
cp -pR private/d104-work/{root.dmg,trust.bin,stage,job.plist} "$w/"
if [[ "${HES_KERNEL_READY:-0}" != 1 ]]; then bash hes/build-kernel.sh; fi
bash hes/prelink-d243.sh
# A reused native kernel may still contain a previous USB/display archive.
python3.14 hes/scripts/test-counter243.py "$w"
python3.14 hes/scripts/test-usb-link243.py "$w"
python3.14 hes/display/verify.py "$w"
private/shim-test/bin/python hes/scripts/test-reset-d49.py "$w/kernel.macho"
python3.14 hes/scripts/verify-hes-aes.py "$w/kernel.macho"
grep -aq 'HES D243 err' "$w/kernel.macho"
bash hes/volume-d88.sh
HES_REV=113 HES_D183=1 HES_D172=1 HES_D171=1 HES_D170=1 HES_D169=1 HES_D168=1 HES_D167=1 HES_D166=1 HES_D165=1 HES_D159=1 HES_D156=1 HES_D153=1 HES_D139=1 HES_D136=1 HES_D135=1 HES_D115=1 HES_D116=1 HES_D117=1 HES_D118=1 HES_D126=1 HES_D110=1 HES_D111=1 HES_D112=1 HES_UFS_D47=1 bash hes/build-uefi.sh
python3.14 hes/scripts/test-layout167.py
python3.14 hes/scripts/test-context171.py
python3.14 hes/scripts/test-usb135.py
python3.14 hes/scripts/test-cb136.py
python3.14 hes/scripts/test-route-d113.py
python3.14 hes/scripts/test-release139.py
python3.14 hes/scripts/test-retained183.py
python3.14 hes/scripts/test-profile243.py
python3.14 hes/scripts/test-plan153.py 243
python3.14 hes/scripts/test-pre156.py
python3.14 hes/scripts/test-map116.py
python3.14 hes/scripts/test-map126.py
python3.14 hes/scripts/test-handoff118.py
HES_PACK_REV=243 bash hes/pack-d46.sh
private/shim-test/bin/python hes/scripts/test-shim-d88.py
private/shim-test/bin/python hes/scripts/test-d88.py
python3.14 hes/scripts/test-pmic-d99.py
(cd private/hes-d243 && shasum -a 256 -c SHA256SUMS)
