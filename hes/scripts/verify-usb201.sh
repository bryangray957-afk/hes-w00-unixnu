#!/bin/bash
# Validate a built D201 and optionally decode a device photograph. No USB writes.
set -euo pipefail
cd "$(dirname "$0")/../.."
w=private/d201-work
(cd private/hes-d201 && shasum -a 256 -c SHA256SUMS)
python3.14 hes/scripts/test-profile201.py
python3.14 hes/scripts/test-pair201.py
python3.14 hes/scripts/test-plan153.py 201 > "$w/combined-replay.log"
test "$(grep -c 'D201 replay' "$w/combined-replay.log")" = 26
uv run --with pillow --with zxing-cpp python hes/scripts/test-capture201.py
python3 hes/scripts/mapper-audit.py "$w" > "$w/combined-mapper.json"
echo 'Host checks passed. Hardware results require a D201 photo.'
if [[ $# == 1 ]]; then
    uv run --with pillow --with zxing-cpp python hes/scripts/read154.py --image "$1" > "$w/combined-photo.json"
    python3 - "$w/combined-photo.json" <<'PY'
import json,sys
r=json.load(open(sys.argv[1]))
if r.get('revision')!=201: raise SystemExit('Expected D201')
for k in ("page_range_mask","pages_distinct","usb_registered","ufs_registered","page_validator_present","cb3_registered",'hs_trial','session_trial','ep0_out_params','ep0_in_params','registry_missing','ep0_command_sent','setup_submitted'):
    print(k, r.get(k,'unknown'))
if r.get('registry_missing')!=[]: print('DMA prerequisites unconfirmed')
PY
fi
