#!/bin/bash
# Compare to NrREwr with just the temporary launchd cache policy changed.
set -eu
cd "$(dirname "$0")/.."
export HES_QUIET_SYMBOLS=1
exec bash hes/build-login-io.sh
