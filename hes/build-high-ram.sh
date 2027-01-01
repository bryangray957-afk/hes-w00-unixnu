#!/bin/bash
# HES-W00 16 GiB unit. Preserve the volatile Data volume and the 6 GiB builds.
set -eu
source "$(dirname "$0")/scripts/hes-toolchain.sh"
cd "$(dirname "$0")/.."
export HES_HIGH_RAM=1
export HES_PANEL_CADENCE=1
"$PYTHON" -B hes/scripts/hes_high_ram.py >&2
exec bash hes/build-stream-io.sh
