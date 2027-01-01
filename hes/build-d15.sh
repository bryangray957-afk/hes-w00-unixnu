#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/.."
umask 077
for stage in build-kernel prelink-d12 volume-d15 build-uefi pack-d15; do
  bash "hes/$stage.sh"
done
private/shim-test/bin/python hes/scripts/test-shim.py
python3.14 hes/scripts/test-d10-text.py
private/shim-test/bin/python hes/scripts/test-d15.py
(cd private/hes-d15 && shasum -a 256 -c SHA256SUMS)
