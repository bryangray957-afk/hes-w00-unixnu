#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/.."
umask 077
for stage in build-kernel prelink-d19 volume-d19 build-uefi pack-d19; do
  bash "hes/$stage.sh"
done
private/shim-test/bin/python hes/scripts/test-shim.py
python3.14 hes/scripts/test-d10-text.py
private/shim-test/bin/python hes/scripts/test-d19.py
(cd private/hes-d19 && shasum -a 256 -c SHA256SUMS)
