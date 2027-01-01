#!/bin/bash
# Validate a built D216 and optionally decode a device photograph. No USB writes.
set -euo pipefail
cd "$(dirname "$0")/../.."
w=private/d216-work
(cd private/hes-d216 && shasum -a 256 -c SHA256SUMS)
python3.14 hes/scripts/test-usb-link216.py "$w"
python3.14 hes/scripts/test-profile216.py
python3.14 hes/scripts/test-pair216.py
python3.14 hes/scripts/test-pinned216.py
python3.14 hes/scripts/test-layout216.py
python3.14 hes/scripts/test-services216.py
python3.14 hes/scripts/test-load216.py
python3.14 hes/scripts/test-nub216.py
python3.14 hes/scripts/test-xdci216.py
python3.14 hes/scripts/test-irq216.py
python3.14 hes/scripts/test-order216.py
python3.14 hes/scripts/test-plan153.py 216 > "$w/combined-replay.log"
test "$(grep -c 'D216 replay' "$w/combined-replay.log")" = 26
uv run --with pillow --with zxing-cpp python hes/scripts/test-capture216.py
python3 hes/scripts/mapper-audit.py "$w" > "$w/combined-mapper.json"
echo 'Host checks passed. Hardware results require a D216 photo.'
if [[ $# == 1 ]]; then
    uv run --with pillow --with zxing-cpp python hes/scripts/read154.py --image "$1" > "$w/combined-photo.json"
    python3 - "$w/combined-photo.json" <<'PY'
import json,sys
r=json.load(open(sys.argv[1]))
if r.get('revision')!=216: raise SystemExit('Expected D216')
for k in ("physical_order","page_offsets_4k","forward_mask","reverse_mask","blocks_16k","sorted_contiguous","iokit_map","direct_map","nub_result","xdci_result","xdci_start_called","powered_halted","irq_attached","irq_masked","irq_config_ok","irq_seen","usb_kexts","metaclasses","matched_active","iokit_scanned","registry_complete","registry_count_capped_63","iokit_services","offset_mask_16k","local_page_check","page_range_mask","pages_distinct","usb_registered","ufs_registered","page_validator_present","cb3_registered",'hs_trial','session_trial','ep0_out_params','ep0_in_params','registry_missing','ep0_command_sent','setup_submitted'):
    print(k, r.get(k,'unknown'))
if r.get('registry_missing')!=[]: print('DMA prerequisites unconfirmed')
PY
fi
