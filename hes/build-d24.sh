#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/.."
umask 077
for stage in root-d24 build-kernel prelink-d24 volume-d24 build-uefi pack-d24; do
  bash "hes/$stage.sh"
done
private/shim-test/bin/python hes/scripts/test-shim.py
python3.14 hes/scripts/test-d10-text.py
private/shim-test/bin/python hes/scripts/test-d24.py
(cd private/hes-d24 && shasum -a 256 -c SHA256SUMS)
