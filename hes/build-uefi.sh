#!/bin/bash
set -eu
source "$(dirname "$0")/scripts/hes-toolchain.sh"
cd "$(dirname "$0")/../upstream"
"$PYTHON" ../hes/scripts/prepare-uefi.py
"$PYTHON" unixnu build firmware -D ../hes --uefi ../private/silicium -j 8
