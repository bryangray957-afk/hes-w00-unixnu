#!/bin/bash
set -eu
cd "$(dirname "$0")/.."
export HES_NATIVE_UI=1
exec bash hes/build-large-ui.sh
