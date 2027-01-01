#!/bin/bash
set -eu
cd "$(dirname "$0")/.."
export HES_RETINA_TRIAL=1
exec bash hes/build-display-recovery.sh
