#!/bin/bash
# Validate a built D217 and optionally decode a device photograph. No USB writes.
set -euo pipefail
cd "$(dirname "$0")/../.."
w=private/d217-work
(cd private/hes-d217 && shasum -a 256 -c SHA256SUMS)
python3.14 hes/scripts/test-usb-link217.py "$w"
python3.14 hes/scripts/test-profile217.py
python3.14 hes/scripts/test-pair217.py
python3.14 hes/scripts/test-pinned217.py
python3.14 hes/scripts/test-layout217.py
python3.14 hes/scripts/test-services217.py
python3.14 hes/scripts/test-load217.py
python3.14 hes/scripts/test-nub217.py
python3.14 hes/scripts/test-xdci217.py
python3.14 hes/scripts/test-irq217.py
python3.14 hes/scripts/test-order217.py
python3.14 hes/scripts/test-plan153.py 217 > "$w/combined-replay.log"
test "$(grep -c 'D217 replay' "$w/combined-replay.log")" = 26
uv run --with pillow --with zxing-cpp python hes/scripts/test-capture217.py
python3 hes/scripts/mapper-audit.py "$w" > "$w/combined-mapper.json"
echo 'Host checks passed. Hardware results require a D217 photo.'
if [[ $# == 1 ]]; then
    uv run --with pillow --with zxing-cpp python hes/scripts/read154.py --image "$1" > "$w/combined-photo.json"
    python3 - "$w/combined-photo.json" <<'PY'
import json,sys
r=json.load(open(sys.argv[1]))
if r.get('revision')!=217: raise SystemExit('Expected D217')
for k in ("physical_order","page_offsets_4k","forward_mask","reverse_mask","blocks_16k","sorted_contiguous","iokit_map","direct_map","nub_result","xdci_result","xdci_start_called","child_start_called","child_start_ok","start_detail","powered_halted","irq_attached","irq_masked","irq_config_ok","irq_seen","usb_kexts","metaclasses","matched_active","iokit_scanned","registry_complete","registry_count_capped_63","iokit_services","offset_mask_16k","local_page_check","page_range_mask","pages_distinct","usb_registered","ufs_registered","page_validator_present","cb3_registered",'hs_trial','session_trial','ep0_out_params','ep0_in_params','registry_missing','ep0_command_sent','setup_submitted'):
    print(k, r.get(k,'unknown'))
if r.get('registry_missing')!=[]: print('DMA prerequisites unconfirmed')
PY
fi
