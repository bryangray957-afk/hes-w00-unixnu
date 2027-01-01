#!/bin/bash
# Validate a built D243 and optionally decode a device photograph. No USB writes.
set -euo pipefail
cd "$(dirname "$0")/../.."
w=private/d243-work
(cd private/hes-d243 && shasum -a 256 -c SHA256SUMS)
python3.14 hes/scripts/test-usb-link243.py "$w"
python3.14 hes/scripts/test-counter243.py "$w"
symbols=$(xcrun nm -u "$w/display/usb/HesXdci.o")
grep -q '_hes_phase243$' <<< "$symbols"
grep -q 'makeUsable' <<< "$symbols"
grep -q '_hes_pm_update243$' <<< "$symbols"
echo "D243 power callbacks and active request verified"
python3.14 hes/scripts/test-profile243.py
python3.14 hes/scripts/test-pair243.py
python3.14 hes/scripts/test-pinned243.py
python3.14 hes/scripts/test-layout243.py
python3.14 hes/scripts/test-services243.py
python3.14 hes/scripts/test-load243.py
python3.14 hes/scripts/test-nub243.py
python3.14 hes/scripts/test-xdci243.py
python3.14 hes/scripts/test-live243.py
python3.14 hes/scripts/test-dma-live243.py
python3.14 hes/scripts/test-command243.py
python3.14 hes/scripts/test-return243.py
python3.14 hes/scripts/test-irq243.py
python3.14 hes/scripts/test-phase243.py
python3.14 hes/scripts/test-order243.py
bash hes/scripts/test-usb194.sh
python3.14 hes/scripts/test-reset-stock243.py
xcrun clang++ -std=c++17 -fsanitize=address,undefined hes/display/test-checkpoint243.cpp -o "$w/test-checkpoint243"
"$w/test-checkpoint243"
echo 'D243 E2 thirty-eight checkpoints, twelve IRQ marks and thirteen live fields, concurrency, duplicates and close passed'
python3.14 hes/scripts/test-ss243.py
python3.14 hes/scripts/test-timing243.py
python3.14 hes/scripts/test-plan153.py 243 > "$w/combined-replay.log"
test "$(grep -c 'D243 replay' "$w/combined-replay.log")" = 26
uv run --with pillow --with zxing-cpp python hes/scripts/test-capture243.py
uv run --with pillow --with zxing-cpp python hes/scripts/test-liveqr243.py
python3 hes/scripts/mapper-audit.py "$w" > "$w/combined-mapper.json"
echo 'DE host checks passed. Decode a D243 photo for hardware results.'
if [[ $# == 1 ]]; then
    uv run --with pillow --with zxing-cpp python hes/scripts/read154.py --image "$1" > "$w/combined-photo.json"
    python3 - "$w/combined-photo.json" <<'PY'
import json,sys
r=json.load(open(sys.argv[1]))
if r.get('revision')!=243: raise SystemExit('Expected D243')
for k in ("physical_order","page_offsets_4k","forward_mask","reverse_mask","blocks_16k","sorted_contiguous","iokit_map","direct_map","nub_result","xdci_result","xdci_start_called","native_returned","native_ok","native_hooks","missing_sequence","hw_interrupters","count_initialized","irq_trace","usable_request","configuration","timeline","publish_requested","state_before","state_after","run_stop","controller_halted","ep0_mask","speed_code","event_enable_low","native_access","missing_property_hashes","native_power_request","native_power_ready","native_irq_request","child_start_called","child_start_ok","gic_idle","gic_triggered","gic_pending","event_source","loop_attached","workloop_callback","hw_mask","hw_arrived","hw_callback","hw_remasked","irq_controllers","irq_specifiers","irq_error_low12","irq_type_low12","provider_power_ok","provider_loop","provider_level_irq","start_detail","powered_halted","irq_attached","irq_masked","irq_config_ok","irq_seen","irq_removal_phase","first_irq_removal_stage","usb_kexts","metaclasses","matched_active","iokit_scanned","registry_complete","registry_count_capped_63","iokit_services","offset_mask_16k","local_page_check","page_range_mask","pages_distinct","usb_registered","ufs_registered","page_validator_present","cb3_registered",'stock_usb','hs_handoff','handoff_preflight','hs_trial','session_trial','ep0_out_params','ep0_in_params','registry_missing','ep0_command_sent','setup_submitted'):
    print(k, r.get(k,'unknown'))
if r.get('registry_missing')!=[]: print('DMA prerequisites unconfirmed')
PY
fi
