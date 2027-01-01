#!/bin/bash
# Focused HES-W00 daily driver checks. No device I/O, no UFS volume tests.
set -euo pipefail
cd "$(dirname "$0")/../.."
umask 077
ulimit -c 0
tmp=$(mktemp -d "${TMPDIR:-/tmp}/hes-tests.XXXXXX")
trap 'rm -rf -- "$tmp"' EXIT
python3.14 -B hes/scripts/test-hes-screen.py
if [[ ${HES_LANDSCAPE:-0} == 1 ]]; then python3.14 -B hes/scripts/test-landscape.py; fi
python3.14 -B hes/scripts/test-location.py
python3.14 -B hes/scripts/test-app-pressure.py
mkdir "$tmp/zone"
xcrun clang -O1 -Wall -Wextra -Werror hes/tests/localtime.c -o "$tmp/localtime-test"
"$tmp/localtime-test" "$tmp/zone"
python3.14 -B hes/scripts/test-daily-report.py
python3.14 -B hes/scripts/test-guest-commands.py
xcrun clang -std=gnu17 -O1 -Wall -Wextra -Werror -fobjc-arc -fsanitize=address,undefined \
    -fno-sanitize-recover=all -Ihes/daily hes/tests/haptic-panel.m -framework IOKit \
    -framework Foundation -o "$tmp/haptic-panel"
"$tmp/haptic-panel"
python3.14 -B hes/scripts/test-ws-activity.py
python3.14 -B hes/scripts/test-frame-flow.py
xcrun clang++ -std=c++17 -O2 -Wall -Wextra -Werror hes/tests/ca-cadence.cpp -o "$tmp/ca-cadence"
"$tmp/ca-cadence"
if [[ ${HES_BALDUR_DESKTOP:-0} == 1 ]]; then
    python3.14 -B hes/scripts/test-fast-submit.py
fi
sed -n '/^#include "HesSyncPair.h"/,/^#ifdef HES_BALDUR_SYNC$/p' hes/display/HesFrameSync.c | sed '$d' >"$tmp/pair-under-test.inc"
xcrun clang -std=c11 -O2 -Wall -Wextra -Werror -Ihes/display -I"$tmp" hes/tests/sync-pair.c -o "$tmp/sync-pair"
for mode in 0 1 2 3 4; do "$tmp/sync-pair" "$mode"; done
python3.14 -B hes/scripts/test-hes-dpu.py
python3.14 -B hes/scripts/test-edge-input.py
python3.14 -B hes/scripts/test-irq-drain.py
python3.14 -B hes/scripts/test-gmu-wait.py
python3.14 -B hes/scripts/test-scanout-wait.py
python3.14 -B hes/ufs/test-canoe-worker.py
python3.14 -B hes/ufs/test-canoe-waits.py
xcrun clang++ -std=c++17 -O1 -Wall -Wextra -Werror -fsanitize=address,undefined \
    -fno-sanitize-recover=all -Iiceland/package/adreno840 hes/tests/gx-power.cpp -o "$tmp/gx-power"
"$tmp/gx-power"
python3.14 -B hes/scripts/test-touch-response.py
python3.14 -B hes/tests/touch_publish.py
python3.14 -B hes/system/test_window_io.py --synthetic-tail
python3.14 -B hes/ufs/test-canoe-s1-stack.py
if [[ ${HES_ROOT_STAGE:-0} == 1 ]]; then python3.14 -B hes/ufs/test-canoe-root.py; fi
if [[ ${HES_UFS_DATA:-0} == 1 ]]; then python3.14 -B hes/ufs/test-canoe-data.py; fi
HES_HID_SLOT_IDS=1 python3.14 -B hes/tests/touch_delivery.py
private/shim-test/bin/python -B hes/scripts/test-menu-height.py
if [[ ${HES_USB_FASTBOOT:-0} == 1 ]]; then python3.14 -B hes/scripts/test-usb-fastboot.py; fi
if [[ ${HES_ROOT_STAGE:-0} == 1 && ${HES_REUSE_M6:-0} == 1 && ${HES_BALDUR_DESKTOP:-0} == 1 ]]; then
    bash hes/scripts/test-usb-dual.sh
fi
if [[ ${HES_REUSE_M6:-0} == 1 ]]; then
    xcrun clang -O1 -Wall -Wextra -Werror hes/tests/retire-controls.c -o "$tmp/retire"
    cp -R "$HES_DAILY_WORK/controls/平板控制.app" "$tmp/"
    "$tmp/retire" "$tmp"
fi
python3.14 -B hes/tests/private-profile.py "$tmp"
python3.14 -B hes/tests/hal.py "$tmp"
python3.14 -B hes/daily/speakers.py "$tmp"
xcrun clang -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=all \
    -c sheng/package/GeniI2c.c -o "$tmp/amp-geni.o"
xcrun clang++ -std=c++17 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined \
    -fno-sanitize-recover=all -I"$tmp" -Ihes/daily -Isheng/package \
    hes/tests/amp-bus.cpp "$tmp/amp-geni.o" -o "$tmp/amp-bus"
"$tmp/amp-bus"
python3.14 -B - "$tmp" <<'PY'
import os,runpy,sys
from pathlib import Path
os.environ.setdefault('HES_DAILY_WORK',sys.argv[1])
build=runpy.run_path('hes/daily/build.py')
tmp=Path(sys.argv[1])
(tmp/'IcelandSmmuBypass.h').write_text(build['stream_header']())
(tmp/'HesFastrpcProto.h').write_text(build['rpc_header']())
(tmp/'QcomQshAls.h').write_text(build['ambient_header']())
from haptics import generate as generate_haptics
generate_haptics(tmp)
from sensors import motion_registry,project_groups,vendor,cache
import json
imu=motion_registry()
assert len(imu)==29 and not any(k in json.loads(cache.read_text()) for k in imu)
source=build['rpc'](tmp,True)
assert '0xafd20000ull' in source and '0xafd30000ull' in source
assert '0xd0020000ull' not in source and 'allocDma32(' not in source
assert 'hes_motion_attach()' in build['motion_qrtr']() and 'hes_motion_' not in build['manual_qrtr']()
# The HES light registry is available in both .117 vendor and runtime
# format. Require the projection to agree for every non-calibrated value.
stk='HES_stk6b9x_0.json'
runtime=json.loads(cache.read_text())
for key,g in project_groups(stk,json.loads((vendor/'config'/stk).read_text())).items():
    def body(t):return next(iter(json.loads(t).values()))
    generated,seen=body(g),body(runtime[key])
    assert generated.keys()==seen.keys()
    for name,v in generated.items():
        if v!=seen[name]:
            assert key.endswith('ch_rgb_scale') and v['ver']=='0' and seen[name]['ver']=='1'
assert json.loads(cache.read_text())==runtime
adsp=build['adsp']()
assert adsp.index('    sheng_qrtr_start();') < adsp.index('    gGlinkStarted = true;')
assert 'hes::sensorSupply' not in adsp
adsp=build['adsp'](True)
assert adsp.index('hes::sensorSupply(rpmhLookupLocked("L1B_E0")') < adsp.index('    sheng_qrtr_start();')
service=Path('hes/daily/HesServices.cpp').read_text()
assert service.index('audio && hes_audio_register()') < service.index('iceland_adsp_start(2)') < service.index('dsp>=12')
PY
"${HES_UNICORN_PYTHON:-/usr/bin/python3}" -B hes/tests/rgb-stock.py
python3.14 -B hes/tests/net-port.py "$tmp"
python3.14 -B hes/tests/battery-worker.py "$tmp"
xcrun clang -std=c11 -O1 -Wall -Wextra -Werror -fsanitize=address,undefined \
    -fno-sanitize-recover=all -I"$tmp" -Isheng/package hes/tests/battery-glink.c \
    sheng/package/QcomGlink.c -o "$tmp/battery-glink"
"$tmp/battery-glink"
python3.14 -B hes/tests/bt-bridge.py "$tmp"
python3.14 -B hes/tests/bt-health.py
xcrun clang -std=c11 -O1 -Wall -Wextra -Werror -fsanitize=address,undefined \
    -fno-sanitize-recover=all hes/tests/coretime.c -o "$tmp/coretime"
"$tmp/coretime"
xcrun clang -std=c11 -O1 -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=all \
    -c sheng/package/QcomSmem.c -o "$tmp/rtc-smem.o"
xcrun clang++ -std=c++17 -O1 -Wall -Wextra -Werror -fsanitize=address,undefined \
    -fno-sanitize-recover=all -Ihes/daily -Isheng/package hes/tests/boardrtc.cpp "$tmp/rtc-smem.o" -o "$tmp/rtc"
"$tmp/rtc"
"${HES_UNICORN_PYTHON:-/usr/bin/python3}" -B hes/tests/rtc-stock.py "$tmp/rtc"
for t in hes/tests/daily-routes.cpp hes/tests/daily.cpp hes/tests/battery-worker.cpp hes/tests/daily-io.cpp hes/tests/daily-dcs.cpp hes/tests/hid-sync.cpp hes/tests/latch-pace.cpp hes/tests/table-index.cpp hes/tests/hamilton.cpp hes/tests/bt-bridge.cpp hes/tests/bt-input.cpp hes/tests/join.cpp hes/tests/sensor-wire.cpp hes/tests/sensor-directory.cpp hes/tests/motion.cpp hes/tests/rgb.cpp hes/tests/fan.cpp hes/tests/system-power.cpp hes/tests/haptics.cpp hes/tests/wifi-rx.cpp hes/tests/wifi-ui.cpp hes/ufs/test-ep0-restart.cpp;do
    xcrun clang++ -std=c++17 -O1 -g -fno-omit-frame-pointer -fsanitize=address,undefined -fno-sanitize-recover=all \
        -I"$tmp" -Ihes/daily -Isheng/package -Isheng/drivers/Ath12kWifi/include "$t" -o "$tmp/check"
    "$tmp/check"
    if [[ $t == hes/tests/fan.cpp ]]; then
        "${HES_UNICORN_PYTHON:-/usr/bin/python3}" -B hes/tests/fan-stock.py "$tmp/check"
    fi
    if [[ $t == hes/tests/haptics.cpp ]]; then
        "${HES_UNICORN_PYTHON:-/usr/bin/python3}" -B hes/tests/haptics-stock.py "$tmp/check"
    fi
    if [[ $t == hes/tests/battery-worker.cpp ]]; then
        for scenario in early late missing wrongrole timeout reset dock stamp stamp-timeout stamp-reject; do "$tmp/check" "$scenario"; done
    fi
done
echo "HES USB EP0 bounded restart OK"
xcrun clang++ -std=c++17 -DSHENG_WIFI_ETHERNET=1 -O1 -fsanitize=address,undefined -fno-sanitize-recover=all \
    "$tmp/wifi-tx.cpp" -o "$tmp/wifi-tx"
"$tmp/wifi-tx"
python3.14 -B - "$tmp" <<'PY'
import os,runpy,sys
from pathlib import Path
runpy.run_path('hes/display/hd224.py')['generate'](Path(sys.argv[1]),os.getenv('HES_HD224_165')=='1')
PY
panel_flags=()
if [[ ${HES_HD224_165:-0} == 1 ]]; then panel_flags=(-DHES_HD224_165=1); fi
xcrun clang++ -std=c++17 -O1 -fsanitize=address,undefined -fno-sanitize-recover=all \
    ${panel_flags[@]+"${panel_flags[@]}"} -I"$tmp" hes/display/test-hd224-sequence.cpp -o "$tmp/display"
"$tmp/display"
echo "HES HD224 command sequence OK"
if [[ ${HES_HD224_165:-0} == 1 ]]; then
    xcrun clang++ -std=c++17 -O1 -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=all \
        -I"$tmp" -Ihes/display hes/display/test-dfps.cpp -o "$tmp/dfps"
    "$tmp/dfps"
fi
if [[ ${HES_DESKTOP_POOL:-0} == 1 ]]; then
    xcrun clang++ -O2 -std=c++17 hes/gpu/test-texture-choice.cpp -o "$tmp/choice"
    "$tmp/choice"
fi
