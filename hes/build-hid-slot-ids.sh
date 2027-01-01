#!/bin/bash
# Isolate the digitizer change on Dv9BLD, with its balanced CPU and UFS policy.
set -eu
cd "$(dirname "$0")/.."
umask 077
export HES_HID_SLOT_IDS=1 HES_S1_FOUR_READS=0
python3.14 -B hes/tests/touch_delivery.py
(
    tmp=$(mktemp -d)
    trap 'rm -f "$tmp/activity" "$tmp/queue"; rmdir "$tmp"' EXIT
    for name in activity queue; do
        xcrun clang++ -std=c++17 -Wall -Wextra -Werror -fsanitize=address,undefined \
            -fno-sanitize-recover=all "hes/tests/hid_$name.cpp" -o "$tmp/$name"
        "$tmp/$name"
    done
)
exec bash hes/build-intf-120.sh
