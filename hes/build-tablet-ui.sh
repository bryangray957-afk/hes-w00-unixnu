#!/bin/bash
set -eu
source "$(dirname "$0")/scripts/hes-toolchain.sh"
cd "$(dirname "$0")/.."
export HES_TABLET_UI=1 HES_RETINA_TRIAL=0 HES_DISPLAY_RECOVERY=1 HES_HIDPI=0
export HES_HD224_120=1 HES_DESKTOP_SCALE=2 HES_NATIVE_UI=1 HES_LARGE_UI=1
export HES_ZH_HANS=1 HES_MEDIUM_SCALE=0 HES_AREA54=0
bash hes/scripts/test-hidpi-120.sh >&2
"$PYTHON" -B hes/scripts/test-tablet-ui.py >&2
"$PYTHON" -B hes/scripts/test-tablet-rows.py >&2
"$PYTHON" -B hes/scripts/test-guest-fastboot.py >&2
exec bash hes/build-exec-io.sh
