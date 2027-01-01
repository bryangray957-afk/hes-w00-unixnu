#!/bin/bash
# HES-W00 only. Keep the native panel geometry and htmtOt input handling.
set -eu
source "$(dirname "$0")/scripts/hes-toolchain.sh"
cd "$(dirname "$0")/.."
umask 077
export HES_UNOCCLUDED=1
if [[ "${HES_NO_ISLAND:-0}" == 1 ]]; then
    "$PYTHON" -B hes/scripts/test-hes-screen.py --system
else
    "$PYTHON" -B hes/scripts/test-hes-screen.py
fi
exec bash hes/build-hid-slot-ids.sh
