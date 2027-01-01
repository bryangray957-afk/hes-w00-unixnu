#!/bin/bash
# Focused HES-W00 daily driver checks. No device I/O, no UFS volume tests.
set -euo pipefail
source "$(dirname "$0")/../scripts/hes-toolchain.sh"
cd "$(dirname "$0")/../.."
umask 077
ulimit -c 0
tmp=$(mktemp -d "${TMPDIR:-/tmp}/hes-tests.XXXXXX")
trap 'rm -rf -- "$tmp"' EXIT
"$PYTHON" -B hes/scripts/test-hes-screen.py
"$PYTHON" -B hes/scripts/test-hes-sources.py
"$PYTHON" -B hes/scripts/test-hes-hygiene.py
"$PYTHON" -B hes/scripts/test-hes-board.py
if [[ ${HES_LANDSCAPE:-0} == 1 ]]; then "$PYTHON" -B hes/scripts/test-landscape.py; fi
"$PYTHON" -B hes/scripts/test-location.py
"$PYTHON" -B hes/scripts/test-app-pressure.py
mkdir "$tmp/zone"
"$CC" -O1 -Wall -Wextra -Werror hes/tests/localtime.c -o "$tmp/localtime-test"
"$tmp/localtime-test" "$tmp/zone"
"$PYTHON" -B hes/scripts/test-daily-report.py
"$PYTHON" -B hes/scripts/test-guest-commands.py
"$CC" -std=gnu17 -O1 -Wall -Wextra -Werror -fobjc-arc -fsanitize=address,undefined \
    -fno-sanitize-recover=all -Ihes/daily hes/tests/haptic-panel.m -framework IOKit \
    -framework Foundation -o "$tmp/haptic-panel"
"$tmp/haptic-panel"
"$CC" -std=gnu17 -O1 -Wall -Wextra -Werror -Wno-unused-parameter -fobjc-arc \
    -fsanitize=address,undefined -fno-sanitize-recover=all hes/tests/bt-panel.m \
    -framework AppKit -framework IOKit -framework IOBluetooth -framework IOBluetoothUI \
    -framework CoreBluetooth -o "$tmp/bt-panel"
"$tmp/bt-panel"
"$PYTHON" -B hes/scripts/test-ws-activity.py
"$PYTHON" -B hes/scripts/test-frame-flow.py
"$CXX" -std=c++17 -O2 -Wall -Wextra -Werror hes/tests/ca-cadence.cpp -o "$tmp/ca-cadence"
"$tmp/ca-cadence"
if [[ ${HES_BALDUR_DESKTOP:-0} == 1 ]]; then
    "$PYTHON" -B hes/scripts/test-fast-submit.py
fi
sed -n '/^#include "HesSyncPair.h"/,/^#ifdef HES_BALDUR_SYNC$/p' hes/display/HesFrameSync.c | sed '$d' >"$tmp/pair-under-test.inc"
"$CC" -std=c11 -O2 -Wall -Wextra -Werror -Ihes/display -I"$tmp" hes/tests/sync-pair.c -o "$tmp/sync-pair"
for mode in 0 1 2 3 4; do "$tmp/sync-pair" "$mode"; done
"$PYTHON" -B hes/scripts/test-hes-dpu.py
"$PYTHON" -B hes/scripts/test-edge-input.py
"$PYTHON" -B hes/scripts/test-irq-drain.py
"$PYTHON" -B hes/scripts/test-gmu-wait.py
"$PYTHON" -B hes/scripts/test-scanout-wait.py
"$PYTHON" -B hes/ufs/test-canoe-worker.py
"$PYTHON" -B hes/ufs/test-canoe-waits.py
"$CXX" -std=c++17 -O1 -Wall -Wextra -Werror -fsanitize=address,undefined \
    -fno-sanitize-recover=all -Iiceland/package/adreno840 hes/tests/gx-power.cpp -o "$tmp/gx-power"
"$tmp/gx-power"
"$PYTHON" -B hes/scripts/test-touch-response.py
"$PYTHON" -B hes/tests/touch_publish.py
"$PYTHON" -B hes/system/test_window_io.py --synthetic-tail
"$PYTHON" -B hes/ufs/test-canoe-s1-stack.py
if [[ ${HES_ROOT_STAGE:-0} == 1 ]]; then "$PYTHON" -B hes/ufs/test-canoe-root.py; fi
if [[ ${HES_UFS_DATA:-0} == 1 ]]; then "$PYTHON" -B hes/ufs/test-canoe-data.py; fi
HES_HID_SLOT_IDS=1 "$PYTHON" -B hes/tests/touch_delivery.py
"$HES_SHIM_PYTHON" -B hes/scripts/test-menu-height.py
if [[ ${HES_USB_FASTBOOT:-0} == 1 ]]; then "$PYTHON" -B hes/scripts/test-usb-fastboot.py; fi
if [[ ${HES_ROOT_STAGE:-0} == 1 && ${HES_REUSE_M6:-0} == 1 && ${HES_BALDUR_DESKTOP:-0} == 1 ]]; then
    bash hes/scripts/test-usb-dual.sh
fi
if [[ ${HES_REUSE_M6:-0} == 1 ]]; then
    "$CC" -O1 -Wall -Wextra -Werror hes/tests/retire-controls.c -o "$tmp/retire"
    cp -R "$HES_DAILY_WORK/controls/平板控制.app" "$tmp/"
    "$tmp/retire" "$tmp"
fi
"$PYTHON" -B hes/tests/private-profile.py "$tmp"
"$PYTHON" -B hes/tests/hal.py "$tmp"
"$PYTHON" -B hes/daily/speakers.py "$tmp"
"$CC" -O1 -g -fsanitize=address,undefined -fno-sanitize-recover=all \
    -c sheng/package/GeniI2c.c -o "$tmp/amp-geni.o"
"$CXX" -std=c++17 -O1 -g -Wall -Wextra -Werror -fsanitize=address,undefined \
    -fno-sanitize-recover=all -I"$tmp" -Ihes/daily -Isheng/package \
    hes/tests/amp-bus.cpp "$tmp/amp-geni.o" -o "$tmp/amp-bus"
"$tmp/amp-bus"
"$PYTHON" -B - "$tmp" <<'PY'
import os,runpy,sys
from pathlib import Path
os.environ.setdefault('HES_DAILY_WORK',sys.argv[1])
build=runpy.run_path('hes/daily/build.py')
tmp=Path(sys.argv[1])
(tmp/'IcelandSmmuBypass.h').write_text(build['stream_header']())
(tmp/'HesFastrpcProto.h').write_text(build['rpc_header']())
(tmp/'QcomQshAls.h').write_text(build['ambient_header']())
(tmp/'QcomGlink.c').write_text(build['sensor_glink']())
assert build['adsp'](True).count('hes_rx_bytes(name,intent_size,intent_count)')==2
assert '"IPCRTR", HES_QRTR_LIMIT, HES_QRTR_COUNT,' in build['motion_qrtr']()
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
assert 'audioAllowed=streamLock && allowed(chosen,hes::audioSensors)' in service
assert 'audio=audioAllowed && (fw&1)' in service
assert 'if(audio)audio=iceland_adsp_start(2);' in service and 'if(audio || !audioAllowed ||' in service
assert service.count('iceland_adsp_start(2);')==2
PY
"${HES_UNICORN_PYTHON:-/usr/bin/python3}" -B hes/tests/rgb-stock.py
"${HES_UNICORN_PYTHON:-/usr/bin/python3}" -B hes/tests/motion-stock.py
"$CC" -std=c11 -O1 -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=all \
    -I"$tmp" -Ihes/daily -Isheng/package hes/tests/qsh-glink.c -o "$tmp/qsh-glink"
"$tmp/qsh-glink"
"$PYTHON" -B hes/tests/net-port.py "$tmp"
"$PYTHON" -B hes/tests/battery-worker.py "$tmp"
"$CC" -std=c11 -O1 -Wall -Wextra -Werror -fsanitize=address,undefined \
    -fno-sanitize-recover=all -I"$tmp" -Isheng/package hes/tests/battery-glink.c \
    -Ihes/daily "$tmp/QcomGlink.c" -o "$tmp/battery-glink"
"$tmp/battery-glink"
"$PYTHON" -B hes/tests/bt-bridge.py "$tmp"
"$PYTHON" -B hes/tests/bt-health.py
"$CC" -std=c11 -fsanitize=address,undefined -c sheng/package/QcomRpmh.c -o "$tmp/rsc.o"
"$CXX" -std=c++17 -O1 -Wall -Wextra -Werror -Isheng/package -fsanitize=address,undefined \
    -fno-sanitize-recover=all hes/tests/rsc.cpp "$tmp/rsc.o" -o "$tmp/rsc"
"$tmp/rsc"
if [[ "${HES_BT_STOCK_REPLAY:-0}" == 1 ]]; then
    "${HES_UNICORN_PYTHON:-/usr/bin/python3}" -B hes/tests/bt-rf.py
fi
if [[ "${HES_VIDEO:-0}" == 1 && "${HES_IRIS_REPLAY:-0}" == 1 ]]; then
    probe=hes/video/HesVideoProbe.cpp
    sed -n '/QcomMdtImage \*image = IOMallocType/,/^    if (!rc \&\& image->relocatable) {/{p;}' "$probe" > "$tmp/video-meta.inc"
    sed -n '/^    if (!rc \&\& image->relocatable) {/,/^    }$/{ /^    if (!rc \&\& image->relocatable) {/!p; }' "$probe" >> "$tmp/video-meta.inc"
    sed -n '/^    if (rc \&\& initialized) {/,/if (image) IOFreeType/p' "$probe" > "$tmp/video-clean.inc"
    sed -n '/^void irqDepth(/,/^bool waitInit(/{ /^bool waitInit(/!p; }; /^void irqThread(/,/^}/p' "$probe" > "$tmp/video-irq.inc"
    "$CXX" -std=c++17 -O1 -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=all -I"$tmp" hes/tests/video-lifecycle.cpp -o "$tmp/video-lifecycle"
    "$tmp/video-lifecycle"
    "$PYTHON" -B hes/tests/video-iris.py
fi
"$CC" -std=c11 -O1 -Wall -Wextra -Werror -fsanitize=address,undefined \
    -fno-sanitize-recover=all hes/tests/coretime.c -o "$tmp/coretime"
"$tmp/coretime"
"$CC" -std=c11 -O1 -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=all \
    -c sheng/package/QcomSmem.c -o "$tmp/rtc-smem.o"
"$CXX" -std=c++17 -O1 -Wall -Wextra -Werror -fsanitize=address,undefined \
    -fno-sanitize-recover=all -Ihes/daily -Isheng/package hes/tests/boardrtc.cpp "$tmp/rtc-smem.o" -o "$tmp/rtc"
"$tmp/rtc"
"${HES_UNICORN_PYTHON:-/usr/bin/python3}" -B hes/tests/rtc-stock.py "$tmp/rtc"
for t in hes/tests/daily-routes.cpp hes/tests/daily.cpp hes/tests/battery-worker.cpp hes/tests/daily-io.cpp hes/tests/daily-dcs.cpp hes/tests/hid-sync.cpp hes/tests/latch-pace.cpp hes/tests/table-index.cpp hes/tests/hamilton.cpp hes/tests/bt-bridge.cpp hes/tests/bt-input.cpp hes/tests/join.cpp hes/tests/sensor-wire.cpp hes/tests/sensor-directory.cpp hes/tests/motion.cpp hes/tests/rgb.cpp hes/tests/fan.cpp hes/tests/system-power.cpp hes/tests/haptics.cpp hes/tests/wifi-rx.cpp hes/tests/wifi-ui.cpp hes/ufs/test-ep0-restart.cpp;do
    "$CXX" -std=c++17 -O1 -g -fno-omit-frame-pointer -fsanitize=address,undefined -fno-sanitize-recover=all \
        -I"$tmp" -Ihes/daily -Isheng/package -Isheng/drivers/Ath12kWifi/include "$t" -o "$tmp/check"
    "$tmp/check"
    if [[ $t == hes/tests/fan.cpp ]]; then
        "${HES_UNICORN_PYTHON:-/usr/bin/python3}" -B hes/tests/fan-stock.py "$tmp/check"
    fi
    if [[ $t == hes/tests/haptics.cpp ]]; then
        "${HES_UNICORN_PYTHON:-/usr/bin/python3}" -B hes/tests/haptics-stock.py "$tmp/check"
    fi
    if [[ $t == hes/tests/battery-worker.cpp ]]; then
        for scenario in early late late-hello partial missing wrongrole timeout reset dock stamp stamp-timeout stamp-reject; do "$tmp/check" "$scenario"; done
    fi
done
echo "HES USB EP0 bounded restart OK"
"$CXX" -std=c++17 -DSHENG_WIFI_ETHERNET=1 -O1 -fsanitize=address,undefined -fno-sanitize-recover=all \
    "$tmp/wifi-tx.cpp" -o "$tmp/wifi-tx"
"$tmp/wifi-tx"
"$PYTHON" -B - "$tmp" <<'PY'
import os,runpy,sys
from pathlib import Path
runpy.run_path('hes/display/hd224.py')['generate'](Path(sys.argv[1]),os.getenv('HES_HD224_165')=='1')
PY
panel_flags=()
if [[ ${HES_HD224_165:-0} == 1 ]]; then panel_flags=(-DHES_HD224_165=1); fi
"$CXX" -std=c++17 -O1 -fsanitize=address,undefined -fno-sanitize-recover=all \
    ${panel_flags[@]+"${panel_flags[@]}"} -I"$tmp" hes/display/test-hd224-sequence.cpp -o "$tmp/display"
"$tmp/display"
echo "HES HD224 command sequence OK"
if [[ ${HES_HD224_165:-0} == 1 ]]; then
    "$CXX" -std=c++17 -O1 -Wall -Wextra -Werror -fsanitize=address,undefined -fno-sanitize-recover=all \
        -I"$tmp" -Ihes/display hes/display/test-dfps.cpp -o "$tmp/dfps"
    "$tmp/dfps"
    "$CC" -O2 -std=gnu17 -Wall -Wextra -Werror -Wno-unused-parameter -fobjc-arc \
        hes/daily/HesRefreshPanel.m -framework AppKit -framework IOKit -o "$tmp/refresh-panel"
    "$tmp/refresh-panel" --self-test
fi
if [[ ${HES_DESKTOP_POOL:-0} == 1 ]]; then
    "$CXX" -O2 -std=c++17 hes/gpu/test-texture-choice.cpp -o "$tmp/choice"
    "$tmp/choice"
fi
