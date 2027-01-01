#!/bin/bash
# Validate a built D224 and optionally decode a device photograph. No USB writes.
set -euo pipefail
cd "$(dirname "$0")/../.."
w=private/d224-work
(cd private/hes-d224 && shasum -a 256 -c SHA256SUMS)
python3.14 hes/scripts/test-usb-link224.py "$w"
python3.14 hes/scripts/test-profile224.py
python3.14 hes/scripts/test-pair224.py
python3.14 hes/scripts/test-pinned224.py
python3.14 hes/scripts/test-layout224.py
python3.14 hes/scripts/test-services224.py
python3.14 hes/scripts/test-load224.py
python3.14 hes/scripts/test-nub224.py
python3.14 hes/scripts/test-xdci224.py
python3.14 hes/scripts/test-irq224.py
python3.14 hes/scripts/test-order224.py
python3.14 hes/scripts/test-plan153.py 224 > "$w/combined-replay.log"
test "$(grep -c 'D224 replay' "$w/combined-replay.log")" = 26
uv run --with pillow --with zxing-cpp python hes/scripts/test-capture224.py
python3 hes/scripts/mapper-audit.py "$w" > "$w/combined-mapper.json"
echo 'Host checks passed. Hardware results require a D224 photo.'
if [[ $# == 1 ]]; then
    uv run --with pillow --with zxing-cpp python hes/scripts/read154.py --image "$1" > "$w/combined-photo.json"
    python3 - "$w/combined-photo.json" <<'PY'
import json,sys
r=json.load(open(sys.argv[1]))
if r.get('revision')!=224: raise SystemExit('Expected D224')
for k in ("physical_order","page_offsets_4k","forward_mask","reverse_mask","blocks_16k","sorted_contiguous","iokit_map","direct_map","nub_result","xdci_result","xdci_start_called","child_start_called","child_start_ok","gic_idle","gic_triggered","gic_pending","event_source","loop_attached","workloop_callback","hw_mask","hw_arrived","hw_callback","hw_remasked","irq_controllers","irq_specifiers","irq_error_low12","irq_type_low12","provider_power_ok","provider_loop","provider_level_irq","start_detail","powered_halted","irq_attached","irq_masked","irq_config_ok","irq_seen","usb_kexts","metaclasses","matched_active","iokit_scanned","registry_complete","registry_count_capped_63","iokit_services","offset_mask_16k","local_page_check","page_range_mask","pages_distinct","usb_registered","ufs_registered","page_validator_present","cb3_registered",'hs_trial','session_trial','ep0_out_params','ep0_in_params','registry_missing','ep0_command_sent','setup_submitted'):
    print(k, r.get(k,'unknown'))
if r.get('registry_missing')!=[]: print('DMA prerequisites unconfirmed')
PY
fi
