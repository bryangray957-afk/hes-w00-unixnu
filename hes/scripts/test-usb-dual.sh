#!/bin/bash
# SPDX-License-Identifier: BSD-2-Clause-Patent
# No USB, GLINK, SPMI, storage or other device access. Use both HES trees.
set -euo pipefail
source "$(dirname "$0")/../scripts/hes-toolchain.sh"
cd "$(dirname "$0")/../.."
umask 077
ulimit -c 0
tmp=$(mktemp -d "${TMPDIR:-/tmp}/hes-usb.XXXXXX")
trap 'rm -rf -- "$tmp"' EXIT
"$PYTHON" -B hes/usb/dual_role.py > "$tmp/table.cpp"
if [[ -r private/d12-work/mac17j ]]; then
    "${HES_UNICORN_PYTHON:-/usr/bin/python3}" -B hes/tests/usb-host-abi.py
fi
# Use the real device session, stream lease and control ring shutdown.
sed '/^#include "command163.h"/,$d' hes/usb/cb3_243.h > "$tmp/usb-bank.inc"
flags=(-std=c++17 -Ihes/usb -I"$tmp" -O1 -Wall -Wextra -Werror -fsanitize=address,undefined
       -fno-sanitize-recover=all -fno-omit-frame-pointer)
"$CXX" "${flags[@]}" -c "$tmp/table.cpp" -o "$tmp/table.o"
sed '/^#include "HesGeniWire.h"/d' hes/usb/HesWcdSwitch.cpp > "$tmp/wcd-wire.inc"
"$CXX" "${flags[@]}" -Isheng/package hes/tests/wcd-retire.cpp -o "$tmp/wcd-retire"
"$tmp/wcd-retire"
for test in display/test-usb148 display/test-usb149 display/test-usb150 display/test-usb151 usb/test-hs243; do
    "$CXX" "${flags[@]}" -DHES_USB_DUAL_ROLE=1 "hes/$test.cpp" -o "$tmp/cold"
    "$tmp/cold"
done
echo 'HES cold and pre-powered handoff, SOFFN rollover and disabled event ring checks OK'
echo 'HES cold EP0/EP1: 312 profiles, stock clocks before reset, completion, ownership and timeout OK'
"$CXX" "${flags[@]}" hes/usb/test-stock243.cpp -o "$tmp/after-reset"
"$tmp/after-reset"
echo 'HES DWC3 post-reset HS/SS, settling, timeout, lost ownership and live DMA rejection OK'
for test in typec dp-alt usb-switch dp-aux dp-pins dp-route dp-frames usb-qmp usb-host-power usb-host-pages usb-host-mapper usb-role usb-speed usb-enumeration usb-bulk; do
    "$CXX" "${flags[@]}" "hes/tests/$test.cpp" "$tmp/table.o" -o "$tmp/$test"
    "$tmp/$test"
    if [[ $test == typec ]]; then
        "${HES_UNICORN_PYTHON:-/usr/bin/python3}" -B hes/tests/ucsi-stock.py "$tmp/$test"
    fi
    if [[ $test == usb-qmp && -r private/boot-input/boot_a.img ]]; then
        "${HES_UNICORN_PYTHON:-/usr/bin/python3}" -B hes/tests/usb-stock-role.py "$tmp/$test"
    fi
    if [[ $test == dp-alt ]]; then
        "${HES_UNICORN_PYTHON:-/usr/bin/python3}" -B hes/tests/dp-alt-stock.py "$tmp/$test"
    fi
    if [[ $test == dp-aux ]]; then
        "${HES_UNICORN_PYTHON:-/usr/bin/python3}" -B hes/tests/dp-wcd-stock.py "$tmp/$test" "$tmp/usb-switch"
    fi
done
"$CC" -std=gnu17 -O1 -Wall -Wextra -Werror -Wno-unused-parameter -fsanitize=address,undefined \
    -fno-sanitize-recover=all hes/tests/usb-bulk-port.c -o "$tmp/bulk-port"
"$tmp/bulk-port"
"$PYTHON" -B hes/scripts/test-usb-bulk.py
"$PYTHON" -B hes/scripts/test-usb-cable.py
"$PYTHON" -B hes/scripts/test-dp-link.py
