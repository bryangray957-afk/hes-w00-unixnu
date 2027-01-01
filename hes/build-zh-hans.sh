#!/bin/bash
set -eu
cd "$(dirname "$0")/.."
export HES_ZH_HANS=1
exec bash hes/build-native-ui.sh
