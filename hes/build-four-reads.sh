#!/bin/bash
# Experiment on 8NDuel. Only change the bound on completed dual-PRD releases.
set -eu
cd "$(dirname "$0")/.."
export HES_S1_FOUR_READS=1
exec bash hes/build-fast-present.sh
