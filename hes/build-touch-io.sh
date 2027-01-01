#!/bin/bash
# Keep the tablet control unchanged outside the six seconds after touch input.
set -eu
cd "$(dirname "$0")/.."
export HES_STAGE_TOUCH=1
exec bash hes/build-tablet-ui.sh
