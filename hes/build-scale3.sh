#!/bin/bash
set -eu
cd "$(dirname "$0")/.."
export HES_DESKTOP_SCALE=3
exec bash hes/build-exec-io.sh
