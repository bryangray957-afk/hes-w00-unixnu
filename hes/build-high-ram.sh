#!/bin/bash
# HES-W00 16 GiB unit. Preserve the volatile Data volume and the 6 GiB builds.
set -eu
cd "$(dirname "$0")/.."
export HES_HIGH_RAM=1
export HES_PANEL_CADENCE=1
python3.14 -B hes/scripts/hes_high_ram.py >&2
exec bash hes/build-stream-io.sh
