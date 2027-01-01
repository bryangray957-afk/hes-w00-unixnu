#!/bin/bash
# HES-W00 only. Keep the native panel geometry and htmtOt input handling.
set -eu
cd "$(dirname "$0")/.."
umask 077
export HES_UNOCCLUDED=1
if [[ "${HES_NO_ISLAND:-0}" == 1 ]]; then
    python3.14 -B hes/scripts/test-hes-screen.py --system
else
    python3.14 -B hes/scripts/test-hes-screen.py
fi
exec bash hes/build-hid-slot-ids.sh
