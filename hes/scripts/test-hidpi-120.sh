#!/bin/bash
set -euo pipefail
source "$(dirname "$0")/../scripts/hes-toolchain.sh"
cd "$(dirname "$0")/../.."
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
"$PYTHON" -B - "$tmp" <<'PY'
import runpy, sys
from pathlib import Path
runpy.run_path('hes/display/hd224.py')['generate'](Path(sys.argv[1]))
PY
for test in test-hd224 test-hd224-sequence; do
    "$CXX" -std=c++17 -fsanitize=address,undefined -I"$tmp" "hes/display/$test.cpp" -o "$tmp/$test"
    "$tmp/$test"
done
"$PYTHON" -B hes/scripts/test-hidpi-zh.py
