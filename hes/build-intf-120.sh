#!/bin/bash
# Compare the HD224 interface against 8NDuel with the same UFS policy.
set -eu
source "$(dirname "$0")/scripts/hes-toolchain.sh"
cd "$(dirname "$0")/.."
umask 077
(
    tmp=$(mktemp -d)
    trap 'rm -f "$tmp/auto"; rmdir "$tmp"' EXIT
    "$CXX" -std=c++17 -Wall -Wextra -Werror -fsanitize=address,undefined \
        -fno-sanitize-recover=all hes/display/test-autorefresh.cpp -o "$tmp/auto"
    "$tmp/auto"
)
export HES_INTF_120=1
exec bash hes/build-fast-present.sh
