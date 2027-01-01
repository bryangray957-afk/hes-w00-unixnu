#!/bin/bash
# Local simulations only. No access to USB or a target block device.
set -euo pipefail
cd "$(dirname "$0")/.."
export PYTHONDONTWRITEBYTECODE=1
source hes/scripts/hes-toolchain.sh
export CC CXX
python_bin=$PYTHON
case "${1:-}" in
    ""|--sources) ;;
    *) echo "Usage: bash hes/test-offline.sh [--sources]" >&2; exit 2 ;;
esac
[[ $# -le 1 ]] || exit 2
"$python_bin" -B -c 'import sys
if not __debug__ or sys.version_info < (3, 11):
    sys.exit("Use Python 3.11+ with assertions enabled")'
if [[ ${1:-} == --sources ]]; then
    for path in upstream/drivers/{Adreno740,GopFramebuffer,QcomGeniSpi} upstream/kits/AdrenoPM4 \
                NativeMetal/cpp iceland/package/adreno840 iceland/package/touch/IcelandTouchNoise.h \
                sheng/package/TouchLid.h ShengHidInput/NativeHidInput.cpp; do
        [[ -e $path ]] || { echo "Missing $path. See hes/PORT.md" >&2; exit 1; }
    done
fi
out=$(mktemp -d)
trap 'rm -rf "$out"' EXIT
run() {
    for script in "$@"; do
        echo "Running $script"
        "$python_bin" -B "$script"
    done
}
run hes/scripts/test-toolchain.py
run hes/scripts/test-hes-sources.py
"$CXX" -std=c++17 -O1 -Wall -Werror -fsanitize=address,undefined -fno-sanitize-recover=all \
    hes/tests/video-recovery.cpp -o "$out/video-recovery"
"$out/video-recovery"
run hes/scripts/test-{boot-events,boot-log-sink,frame-report,login-display-report,od-report,ufs-boot-summary,watch190}.py
run hes/scripts/test-{desktop-watchdog,present-report,clock-report,app-pressure}.py
run hes/scripts/test-{hes-dpu,gen8-pipes,texture-events}.py hes/tests/touch_pair.py
"$CXX" -std=c++17 -fsanitize=address,undefined hes/tests/touch.cpp -o "$out/touch"
"$out/touch"
"$CXX" -std=c++17 -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=all \
    hes/tests/hid_queue.cpp -o "$out/hid-queue"
"$out/hid-queue"
"$CXX" -std=c++17 -fsanitize=address,undefined -fno-sanitize-recover=all \
    hes/scripts/test-source-sample.cpp -o "$out/source-sample"
"$out/source-sample"
run hes/ufs/test-canoe-{client,s1-stack,s1-diag,esi,worker,waits,parallel,depth,dispatch}.py
run hes/system/test_{async_window,window_alloc}.py
bash hes/ufs/test.sh
if [[ ${1:-} == --sources ]]; then
    run hes/scripts/test-hes-upl-alloc.py
    run hes/scripts/test-write-bands.py
    run hes/scripts/test-symbol-seed.py
    "$CXX" -std=c++17 -Wall -Werror -O1 -fsanitize=address,undefined -fno-sanitize-recover=all \
        -Iupstream/drivers/GopFramebuffer hes/display/test-medium-scale.cpp -o "$out/medium-scale"
    "$out/medium-scale"
    "$CXX" -std=c++17 -Wall -Werror -O2 -fsanitize=address,undefined -fno-sanitize-recover=all \
        -Iupstream/drivers/GopFramebuffer hes/display/test-area54.cpp -o "$out/area54"
    "$out/area54"
    PYTHONPATH=hes/display "$python_bin" -B -c 'import hd224,pathlib,sys;hd224.generate(pathlib.Path(sys.argv[1]))' "$out"
    "$CXX" -std=c++17 -Wall -Werror -fsanitize=address,undefined -fno-sanitize-recover=all \
        -I"$out" hes/display/test-hd224.cpp -o "$out/hd224"
    "$out/hd224"
    for stability in 0 1 quiet drag track; do
        flags=()
        if [[ $stability == track ]]; then flags+=(-DHES_TOUCH_TRACK=1 -DHES_DRAG_GUARD=1 -DHES_TOUCH_QUIET_START=1); fi
        if [[ $stability != 0 ]]; then flags+=(-DHES_TOUCH_STABILITY=1); fi
        if [[ $stability == quiet || $stability == drag ]]; then flags+=(-DHES_TOUCH_QUIET_START=1); fi
        if [[ $stability == drag ]]; then flags+=(-DHES_DRAG_GUARD=1); fi
        "$CXX" -std=c++17 -fsanitize=address,undefined -fno-sanitize-recover=all \
            -Iupstream/drivers/QcomGeniSpi ${flags[@]+"${flags[@]}"} hes/tests/goodix.cpp \
            hes/package/HesGoodix.cpp hes/package/HesThp.cpp -o "$out/goodix-$stability"
        "$out/goodix-$stability"
    done
    "$CXX" -std=c++17 -fsanitize=address,undefined -fno-sanitize-recover=all -DHES_AFE_AUDIT=1 -Iupstream/drivers/QcomGeniSpi hes/tests/afe_audit.cpp hes/package/HesGoodix.cpp hes/package/HesThp.cpp -o "$out/afe"
    "$out/afe"
    "$CXX" -std=c++17 -O1 -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=all -DHES_AFE_PAIR=1 -DHES_TOUCH_STABILITY=1 -DHES_TOUCH_QUIET_START=1 -Iupstream/drivers/QcomGeniSpi hes/tests/afe_pair.cpp hes/package/HesGoodix.cpp hes/package/HesThp.cpp -o "$out/afe_pair"
    "$out/afe_pair"
    run hes/tests/{gpi,touch_publish,touch_delivery}.py
    run hes/scripts/test-iceland-display.py hes/scripts/test-ws-activity.py
    run hes/scripts/test-{surface-probe,gen8-clear,gen8-preamble,gen8-ring}.py
fi
echo "HES offline tests passed ${1:-without external sources}"
