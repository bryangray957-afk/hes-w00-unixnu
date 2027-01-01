#!/bin/bash
# The meter is opt-in and never initiates a read test at boot or login.
set -eu
source "$(dirname "$0")/scripts/hes-toolchain.sh"
cd "$(dirname "$0")/.."
"$PYTHON" -B hes/scripts/test-guest-ufs-read.py >&2
export HES_READ_METER=1
exec bash hes/build-touch-io.sh
