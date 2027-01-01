#!/bin/bash
set -eu
cd "$(dirname "$0")/.."
export HES_LARGE_UI=1 HES_MEDIUM_SCALE=0 HES_AREA54=0
exec bash hes/build-scale3.sh
