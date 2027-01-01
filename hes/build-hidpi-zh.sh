#!/bin/bash
set -eu
cd "$(dirname "$0")/.."
export HES_HIDPI=1 HES_ZH_HANS=1 HES_NATIVE_UI=1 HES_LARGE_UI=1
export HES_DESKTOP_SCALE=2 HES_MEDIUM_SCALE=0 HES_AREA54=0 HES_HD224_120=${HES_HD224_120:-0}
exec bash hes/build-exec-io.sh
