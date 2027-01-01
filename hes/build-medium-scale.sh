#!/bin/bash
set -eu
cd "$(dirname "$0")/.."
export HES_DESKTOP_SCALE=2 HES_MEDIUM_SCALE=1
exec bash hes/build-exec-io.sh
