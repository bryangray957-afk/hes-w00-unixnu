#!/bin/bash
# The meter is opt-in and never initiates a read test at boot or login.
set -eu
cd "$(dirname "$0")/.."
python3.14 -B hes/scripts/test-guest-ufs-read.py >&2
export HES_READ_METER=1
exec bash hes/build-touch-io.sh
