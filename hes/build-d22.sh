#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/.."
umask 077
for stage in root-d22 build-kernel prelink-d22 volume-d22 build-uefi pack-d22; do
  bash "hes/$stage.sh"
done
private/shim-test/bin/python hes/scripts/test-shim.py
python3.14 hes/scripts/test-d10-text.py
private/shim-test/bin/python hes/scripts/test-d22.py
(cd private/hes-d22 && shasum -a 256 -c SHA256SUMS)
