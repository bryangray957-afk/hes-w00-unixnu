#!/bin/bash
set -euo pipefail
w=$1
d="$w/d121-work"
grep -q '^#define HES_RAM_RETURN 1' "$d/display/HesProbe.cpp"
grep -q 'if(valid)hesRunAndReturn(' "$d/display/HesProbe.cpp"
# Early display startup consumes the pending device before IOBSD exists,
# so neither the status panel nor the automatic Fastboot return runs.
if grep -q '^#define HES_ACTIVE_BATCH 1' "$d/display/HesProbe.cpp"; then
  if grep -Eq '^[[:space:]]*native_legacy_display_late_probe[[:space:]]*[(]' "$d/display/HesProbe.cpp"; then
    echo 'Refusing early display call before IOBSD publication' >&2
    exit 1
  fi
fi
grep -aq 'HES RAM return D146 after observation' "$d/kernel.macho"
grep -aq 'HES D146 err' "$d/kernel.macho"
mtype -i "$w/hes-d121/decoded.img" ::EFI/UniXNU/Payloads/scratch-data.img | cmp - "$d/root.img"
HES_TEST_RAM_INPUT="$d/ram-input.sh" python3 hes/scripts/test-d104-service.py
if grep -q 'mRelease139Guid' private/silicium/Platforms/Honor/hesPkg/DarwinBoot/DarwinBoot.c; then
  grep -aq 'HES SEC cleanup record' "$d/kernel.macho"
  python3 hes/scripts/test-release139.py
fi
python3 hes/ufs/verify_exit_image.py "$w"
(cd "$w/release" && shasum -a 256 -c SHA256SUMS)
