#!/bin/bash
# 9Jooys desktop control. Keep the original disposable Data policy and traces.
set -eu
source "$(dirname "$0")/scripts/hes-toolchain.sh"
cd "$(dirname "$0")/.."
umask 077
seed=private/hes16/data-hes-bootjobs28
hash=388ffd7860c766ceec9834f277a9f7e47247a1b74c29dc5784112f2d37df68d6
if [[ ! -e "$seed.dbr" ]]; then
  cp -n "$HES_APP_SEED" "$seed.dbr"
fi
echo "$hash  $seed.dbr" | shasum -a 256 -c - >&2
if [[ ! -e "$seed.sha256" ]]; then printf '%s\n' "$hash" > "$seed.sha256"; fi
[[ $(cat "$seed.sha256") == "$hash" ]]
export HES_APP_BASELINE=1 HES_ICELAND_DISPLAY=0 HES_ICELAND_CA=0 HES_DYLD_ALIGN16K=0
if [[ "${HES_QUIET_SYMBOLS:-0}" == 1 ]]; then
  [[ "${HES_PAGE_SIZE:-4096}" == 4096 && "${HES_KERNEL_ONLY:-0}" == 0 ]]
  "$PYTHON" -B hes/scripts/hes_symbol_seed.py >&2
  if [[ "${HES_LARGE_UI:-0}" == 1 ]]; then "$PYTHON" -B hes/scripts/hes_large_seed.py >&2; fi
fi
export HES_UI_POWER=${HES_UI_POWER:-0} HES_CPU_LOAD=${HES_CPU_LOAD:-1} HES_INTERACTIVE_CPU=${HES_INTERACTIVE_CPU:-1}
export HES_STAGE_SMALL=${HES_STAGE_SMALL:-1} HES_CQ_WAIT=measure
if [[ ${HES_ALB_DAILY:-0} == 1 ]]; then export HES_CQ_WAIT=adaptive; fi
export HES_S1_PAIR_RELEASE=1 HES_S1_DIAG=1 HES_HID_QUEUE_DIAG=1 HES_BOOTJOBS=1
exec bash hes/build-rmy-control.sh
