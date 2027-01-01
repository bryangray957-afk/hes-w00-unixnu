#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/.."
export UNIXNU_UNIQUE_CHIP_ID
UNIXNU_UNIQUE_CHIP_ID=$(<private/hes-d15/platform-seed)
bash hes/volume-d12.sh
