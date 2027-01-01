#!/bin/bash
set -eu
cd "$(dirname "$0")/.."
export HES_LAUNCH_IO=1
exec bash hes/build-afe-pair.sh
