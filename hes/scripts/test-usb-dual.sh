#!/bin/bash
# SPDX-License-Identifier: BSD-2-Clause-Patent
# No USB, GLINK, SPMI, storage or other device access. Use both HES trees.
set -euo pipefail
cd "$(dirname "$0")/../.."
umask 077
ulimit -c 0
tmp=$(mktemp -d "${TMPDIR:-/tmp}/hes-usb.XXXXXX")
trap 'rm -rf -- "$tmp"' EXIT
python3.14 -B hes/usb/dual_role.py > "$tmp/table.cpp"
# Use the real device session, stream lease and control ring shutdown.
sed '/^#include "command163.h"/,$d' hes/usb/cb3_243.h > "$tmp/usb-bank.inc"
flags=(-std=c++17 -Ihes/usb -I"$tmp" -O1 -Wall -Wextra -Werror -fsanitize=address,undefined
       -fno-sanitize-recover=all -fno-omit-frame-pointer)
xcrun clang++ "${flags[@]}" -c "$tmp/table.cpp" -o "$tmp/table.o"
for test in display/test-usb151 usb/test-hs243; do
    xcrun clang++ "${flags[@]}" -DHES_USB_DUAL_ROLE=1 "hes/$test.cpp" -o "$tmp/cold"
    "$tmp/cold"
done
echo 'HES cold handoff, SOFFN rollover and disabled event ring checks OK'
echo 'HES cold EP0/EP1: 312 profiles, stock clocks before reset, completion, ownership and timeout OK'
xcrun clang++ "${flags[@]}" hes/usb/test-stock243.cpp -o "$tmp/after-reset"
"$tmp/after-reset"
echo 'HES DWC3 post-reset HS/SS, settling, timeout, lost ownership and live DMA rejection OK'
for test in typec dp-alt dp-aux dp-pins dp-route dp-frames usb-qmp usb-switch usb-host-pages usb-role usb-speed usb-bulk; do
    xcrun clang++ "${flags[@]}" "hes/tests/$test.cpp" "$tmp/table.o" -o "$tmp/$test"
    "$tmp/$test"
    if [[ $test == usb-qmp && -r private/boot-input/boot_a.img ]]; then
        "${HES_UNICORN_PYTHON:-/usr/bin/python3}" -B hes/tests/usb-stock-role.py "$tmp/$test"
    fi
    if [[ $test == dp-alt ]]; then
        "${HES_UNICORN_PYTHON:-/usr/bin/python3}" -B hes/tests/dp-alt-stock.py "$tmp/$test"
    fi
done
xcrun clang -std=gnu17 -O1 -Wall -Wextra -Werror -Wno-unused-parameter -fsanitize=address,undefined \
    -fno-sanitize-recover=all hes/tests/usb-bulk-port.c -o "$tmp/bulk-port"
"$tmp/bulk-port"
python3.14 -B hes/scripts/test-usb-bulk.py
python3.14 -B hes/scripts/test-usb-cable.py
python3.14 -B hes/scripts/test-dp-link.py
