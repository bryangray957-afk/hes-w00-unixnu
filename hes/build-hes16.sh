#!/bin/bash
set -euo pipefail
source "$(dirname "$0")/scripts/hes-toolchain.sh"
cd "$(dirname "$0")/.."
umask 077
export CCC_OVERRIDE_OPTIONS='#+-Wno-incompatible-sysroot x-Wno-unused-but-set-global'
if [[ "${HES_PUBLIC_CI:-0}" == 1 ]]; then
  export CCC_OVERRIDE_OPTIONS="${CCC_OVERRIDE_OPTIONS} x-Wno-unnecessary-virtual-specifier +-Wno-unknown-warning-option +-DHES_UNIXNU_BASE=83216384u"
  if [[ "${HES_EARLY_DIAG:-0}" == 1 ]]; then
    export CCC_OVERRIDE_OPTIONS="${CCC_OVERRIDE_OPTIONS} +-DHES_HUD_DIAG=1"
  fi
fi
# Legacy script name. HES-W00 requires 4 KiB translations.
case "${HES_PAGE_SIZE:-4096}" in
  4096|16384) export UNIXNU_PAGE_SIZE="${HES_PAGE_SIZE:-4096}" ;;
  *) echo "Unsupported page size" >&2; exit 2 ;;
esac
export HES_OFFLINE_OD=1
export HES_ACTIVE_BATCH=1 HES_SYSTEM_ROOT=1 HES_DATA_ROOT=1 HES_JOINT_USB=1
if [[ "${HES_DPU:-0}" == 1 && "${HES_PUBLIC_CI:-0}" != 1 ]]; then
  "$PYTHON" -B hes/scripts/check-hes-display.py >&2
  "$PYTHON" -B hes/scripts/test-hes-dpu.py >&2
fi
# Stop before any Data preparation or boot image packaging.
case "${HES_KERNEL_ONLY:-0}" in
  1) exec bash hes/build-ufs-passive.sh ;;
  0) ;;
  *) echo "Unsupported HES_KERNEL_ONLY value" >&2; exit 2 ;;
esac
mkdir -p private/hes16
if [[ ! -f private/hes16/data-od.dbr ]]; then
  "$PYTHON" -B hes/scripts/prepare-od16.py
fi
if [[ "${HES_AUTO_LOGIN:-0}" == 1 && ! -f private/hes16/data-hes-login.dbr ]]; then
  "$PYTHON" -B hes/scripts/prepare-hes-login.py
fi
if [[ "${HES_DOCK_VISIBLE:-0}" == 1 ]]; then
  [[ "${HES_DESKTOP_AWAKE:-0}" == 1 ]]
fi
if [[ "${HES_DESKTOP_AWAKE:-0}" == 1 ]]; then
  [[ "${HES_AUTO_LOGIN:-0}" == 1 ]]
  if [[ ! -f private/hes16/data-hes-awake.dbr ]]; then "$PYTHON" -B hes/scripts/prepare-hes-awake.py; fi
  if [[ "${HES_DOCK_VISIBLE:-0}" == 1 && ! -f private/hes16/data-hes-quiet.dbr ]]; then
    "$PYTHON" -B hes/scripts/prepare-hes-dock.py
  fi
  if [[ "${HES_USB_SSH:-0}" == 1 ]]; then "$PYTHON" -B hes/scripts/prepare-hes-usb.py; fi
  "$PYTHON" -B hes/scripts/verify-hes-login.py
  if [[ "${HES_BOOTJOBS:-0}" == 1 && ! -f private/hes16/data-hes-bootjobs.dbr ]]; then
    "$PYTHON" -B hes/scripts/prepare-hes-bootjobs.py
  fi
fi
log=$(mktemp)
trap 'rm -f "$log"' EXIT
if [[ -n ${HES_RECHECK_PREFLIGHT:-} ]]; then
  # Rebuild the private inputs and check the existing packed files against
  # them. Never replace a completed preflight or resume over a release.
  [[ ${HES_DAILY:-0} == 1 && ${HES_REUSE_M6:-0} == 1 && $HES_RECHECK_PREFLIGHT =~ ^[a-zA-Z0-9]{6}$ ]]
  w="$PWD/private/ufs-active.$HES_RECHECK_PREFLIGHT"
  for item in "$w" "$w/release" "$w/hes-d121" "$w/d121-work" "$w/status" "$w/release/preflight.txt.tmp" "$w/hes-d121/SHA256SUMS" "$w/hes-d121/hes-w00-d121-debug-v4.img"; do
    [[ -O $item && ! -L $item ]]
  done
  [[ $(cat "$w/status") == verified && -f $w/release/preflight.txt.tmp &&
     ! -e $w/release/preflight.txt && ! -e $w/linked.txt && ! -e $w/external ]]
  (cd "$w/hes-d121" && shasum -a 256 -c SHA256SUMS)
  if [[ -f $w/release/SHA256SUMS ]]; then
    [[ -O $w/release/SHA256SUMS && ! -L $w/release/SHA256SUMS ]]
    (cd "$w/release" && shasum -a 256 -c SHA256SUMS)
  else
    # A failure before preflight-e9 copied the payload has no release
    # manifest yet. Never resume over an unverified, partial image.
    [[ ! -L $w/release/SHA256SUMS &&
       -z $(find "$w/release" -mindepth 1 ! -name preflight.txt.tmp -print -quit) ]]
  fi
  # The normal kernel build creates the paired audio HALs and USB/RGB
  # tools in the temporary job directory. Recreate their reference bytes
  # on resume so preflight can compare the already packed copies.
  PYTHONPATH=hes/scripts "$PYTHON" -B - <<'PY'
import hes_daily as daily
target=daily.work()/'recheck-bin'
target.mkdir()
daily.build_tools(target)
if daily.mic_enabled():
    for folder,addon in daily.audio_addons():
        addon['build'](daily.work()/folder)
PY
  printf '%s\n' "$w"
else
  bash hes/build-ufs-passive.sh | tee "$log"
  w=$(head -1 "$log")
fi
mkdir -p "$w/release"
"$PYTHON" -B hes/scripts/preflight-e9.py "$w" | tee "$w/release/preflight.txt.tmp"
mv "$w/release/preflight.txt.tmp" "$w/release/preflight.txt"
