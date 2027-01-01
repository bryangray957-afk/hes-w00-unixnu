#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/.."
bash hes/build-kernel.sh
python3.14 hes/scripts/check-chains.py upstream/out/hes/*/*/kernel/kernel.macho
bash hes/build-uefi.sh
(cd upstream && python3.14 unixnu payload -D ../hes)
bash hes/pack-native.sh
private/shim-test/bin/python hes/scripts/test-shim.py
private/shim-test/bin/python hes/scripts/test-d9.py
python3.14 hes/scripts/test-d9-text.py
