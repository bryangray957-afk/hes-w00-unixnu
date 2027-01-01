#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/.."
bash hes/build-kernel.sh
python3.14 hes/scripts/check-chains.py upstream/out/hes/*/*/kernel/kernel.macho
bash hes/build-uefi.sh
(cd upstream && python3.14 unixnu payload -D ../hes)
bash hes/pack-native.sh
private/shim-test/bin/python hes/scripts/test-shim.py
private/shim-test/bin/python hes/scripts/test-d11.py
python3.14 hes/scripts/test-d10-text.py
/opt/homebrew/opt/llvm/bin/llvm-nm -n upstream/out/hes/*/*/tree/build/xnu/ios-obj/*/mach*.unstripped >private/hes-d11/kernel-symbols.txt
python3.14 hes/scripts/verify-post.py private/hes-d11/hes-w00-d11-debug-v4.img
