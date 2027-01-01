#!/bin/bash
set -eu
cd "$(dirname "$0")/.."
export HES_LOGIN_DIRECT=1
exec bash hes/build-medium-io.sh
