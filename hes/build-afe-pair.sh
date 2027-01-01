#!/bin/bash
set -eu
cd "$(dirname "$0")/.."
export HES_AFE_AUDIT=0 HES_AFE_PAIR=1 HES_TOUCH_TRACK=0
export HES_TOUCH_STABILITY=1 HES_TOUCH_QUIET_START=1 HES_DRAG_GUARD=0
exec bash hes/build-iceland-ui.sh
