#!/bin/bash
set -eu
source "$(dirname "$0")/scripts/hes-toolchain.sh"
cd "$(dirname "$0")/../upstream"
if [[ "${HES_EDGE:-0}" == 1 ]]; then
  [[ "${HES_DESKTOP:-0}" == 1 ]]
  export CCC_OVERRIDE_OPTIONS="${CCC_OVERRIDE_OPTIONS:-#} +-D__ARM_AMP__=1"
fi
"$PYTHON" unixnu defconfig hes_macos_defconfig -D ../hes
"$PYTHON" ../hes/system/root_config.py
if [[ "${HES_SYSTEM_ROOT:-0}" == 1 ]]; then
  export MAKEFLAGS="${MAKEFLAGS:-} vfs_syscalls.o_CFLAGS_ADD=-DXNU_OWNER_ROOT_AUDIT=1"
fi
if [[ "${HES_HIGH_RAM:-0}" == 1 ]]; then
  export MAKEFLAGS="${MAKEFLAGS:-} vm_pageout.o_CFLAGS_ADD=-DHES_HIGH_RAM=1"
fi
if [[ "${HES_DAILY:-0}" == 1 ]]; then
  export MAKEFLAGS="${MAKEFLAGS:-} pmap.o_CFLAGS_ADD=-DHES_DAILY_DMA=1"
fi
if [[ "${HES_REUSE_M6:-0}" == 1 ]]; then
  # The XNU baseline already owns kern_exec.o_CFLAGS_ADD for root mounts.
  export MAKEFLAGS="${MAKEFLAGS:-} kern_exec.o_INCFLAGS=-DHES_M6_SYSTEM_BT=1"
fi
if [[ "${HES_C4:-0}" == 1 ]]; then
  export MAKEFLAGS="${MAKEFLAGS:-} cpu.o_CFLAGS_ADD=-DHES_C4=1"
fi
# XNU make does not always invalidate objects on a per-file CFLAGS change.
# Invalidate just pmap and its link target when switching peripheral modes.
"$PYTHON" -B ../hes/scripts/hes-pmap-mode.py prepare
# Keep __FILE__ source-relative so the full macOS fileset fits __PRELINK_TEXT.
if [[ "${HES_DATA_ROOT:-0}" == 1 ]]; then
  export CCC_OVERRIDE_OPTIONS="${CCC_OVERRIDE_OPTIONS:-#} +-fmacro-prefix-map=$PWD/out/hes/macos-27.3-26C5035r/hes_macos/tree/.cache/xnu-work/="
fi
if [[ "${HES_PUBLIC_CI:-0}" == 1 && "${HES_EARLY_DIAG:-0}" == 1 ]]; then
  export MAKEFLAGS="${MAKEFLAGS:-} arm_init.o_CFLAGS_ADD=-DHES_QUIET_BOOT=1 start.o_INCFLAGS=-DHES_EARLY_PIXEL_TRACE=1"
elif [[ "${HES_QUIET_BOOT:-0}" == 1 ]]; then
  export MAKEFLAGS="${MAKEFLAGS:-} arm_init.o_CFLAGS_ADD=-DHES_QUIET_BOOT=1 start.o_SFLAGS_ADD=-DHES_QUIET_BOOT=1 start.o_INCFLAGS=-DHES_QUIET_BOOT=1"
else
  export MAKEFLAGS="${MAKEFLAGS:-} start.o_INCFLAGS=-DHES_EARLY_PIXEL_TRACE=1"
fi
"$PYTHON" unixnu kernel --skip-prelink -j 8
"$PYTHON" -B ../hes/scripts/hes-pmap-mode.py verify
