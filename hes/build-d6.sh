#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/.."
bash hes/build-kernel.sh
bash hes/build-uefi.sh
(cd upstream && python3.14 unixnu payload -D ../hes)
bash hes/pack-native.sh
private/shim-test/bin/python hes/scripts/test-shim.py
private/shim-test/bin/python hes/scripts/test-d6.py
