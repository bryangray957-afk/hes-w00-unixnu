#!/bin/bash
# Validate a built D210 and optionally decode a device photograph. No USB writes.
set -euo pipefail
cd "$(dirname "$0")/../.."
w=private/d210-work
(cd private/hes-d210 && shasum -a 256 -c SHA256SUMS)
python3.14 hes/scripts/test-usb-link210.py "$w"
python3.14 hes/scripts/test-profile210.py
python3.14 hes/scripts/test-pair210.py
python3.14 hes/scripts/test-pinned210.py
python3.14 hes/scripts/test-layout210.py
python3.14 hes/scripts/test-services210.py
python3.14 hes/scripts/test-plan153.py 210 > "$w/combined-replay.log"
test "$(grep -c 'D210 replay' "$w/combined-replay.log")" = 26
uv run --with pillow --with zxing-cpp python hes/scripts/test-capture210.py
python3 hes/scripts/mapper-audit.py "$w" > "$w/combined-mapper.json"
echo 'Host checks passed. Hardware results require a D210 photo.'
if [[ $# == 1 ]]; then
    uv run --with pillow --with zxing-cpp python hes/scripts/read154.py --image "$1" > "$w/combined-photo.json"
    python3 - "$w/combined-photo.json" <<'PY'
import json,sys
r=json.load(open(sys.argv[1]))
if r.get('revision')!=210: raise SystemExit('Expected D210')
for k in ("physical_order","page_offsets_4k","forward_mask","reverse_mask","blocks_16k","sorted_contiguous","metaclasses","matched_active","iokit_scanned","registry_complete","registry_count_capped_63","iokit_services","offset_mask_16k","local_page_check","page_range_mask","pages_distinct","usb_registered","ufs_registered","page_validator_present","cb3_registered",'hs_trial','session_trial','ep0_out_params','ep0_in_params','registry_missing','ep0_command_sent','setup_submitted'):
    print(k, r.get(k,'unknown'))
if r.get('registry_missing')!=[]: print('DMA prerequisites unconfirmed')
PY
fi
