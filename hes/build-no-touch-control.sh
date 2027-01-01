#!/bin/bash
# Compare against Yv5HJ9 without changing storage or power policy.
set -eu
cd "$(dirname "$0")/.."
export HES_GOODIX=0
exec bash hes/build-rmy-control.sh
