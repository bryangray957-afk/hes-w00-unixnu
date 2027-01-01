#!/bin/bash
# Compare against the meter build with only the desktop CPU request policy changed.
set -eu
cd "$(dirname "$0")/.."
export HES_BALANCED_DVFS=1
exec bash hes/build-ufs-meter.sh
