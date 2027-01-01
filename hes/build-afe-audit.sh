#!/bin/bash
# Sensor diagnostics only. Touch will not operate the desktop.
set -eu
cd "$(dirname "$0")/.."
export HES_AFE_AUDIT=1 HES_TOUCH_TRACK=0 HES_DRAG_GUARD=0
export HES_TOUCH_QUIET_START=0 HES_TOUCH_STABILITY=0
exec bash hes/build-iceland-ui.sh
