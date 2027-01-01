#!/bin/bash
set -eu
cd "$(dirname "$0")/.."
export HES_STAGE_SMALL=1 HES_STAGE_MEDIUM=1
exec bash hes/build-launch-io.sh
