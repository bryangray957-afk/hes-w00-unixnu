#!/bin/bash
# Private CPU slots only. Preserve the balanced governor and manual scale.
set -eu
cd "$(dirname "$0")/.."
export HES_FAST_PRESENT=1
exec bash hes/build-high-ram.sh
