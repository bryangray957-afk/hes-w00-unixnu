#!/bin/bash
set -eu
cd "$(dirname "$0")/.."
export HES_EXEC_VOTE=1
exec bash hes/build-symbol-io.sh
