#!/bin/bash
# Compare with the balanced governor, keeping the DMA mapping fallback.
set -eu
cd "$(dirname "$0")/.."
export HES_STAGE_STREAM=1
exec bash hes/build-balanced-io.sh
