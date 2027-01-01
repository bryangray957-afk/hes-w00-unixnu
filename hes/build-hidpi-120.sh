#!/bin/bash
set -eu
cd "$(dirname "$0")/.."
export HES_HD224_120=1
exec bash hes/build-hidpi-zh.sh
