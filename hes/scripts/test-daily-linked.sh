#!/bin/bash
set -euo pipefail
source "$(dirname "$0")/../scripts/hes-toolchain.sh"
cd "$(dirname "$0")/../.."
umask 077
candidate=${1:?expected offline candidate}
(cd "$candidate/release"; shasum -a 256 -c SHA256SUMS)
{
    "$PYTHON" -B hes/scripts/test-handoff.py --packed
    if [[ ${HES_ROOT_STAGE:-0} == 1 ]]; then
        "$PYTHON" -B hes/system/test-root-verify.py
        "$PYTHON" -B hes/scripts/test-hes-priority.py
        "$PYTHON" -B hes/scripts/test-persona-snapshot.py
    fi
    if [[ ${HES_YK_DAILY:-0} == 1 ]]; then
        tests=(fast-present-linked s1-revoke-linked hid-ids-linked)
        "$PYTHON" -B hes/scripts/test-yk-daily.py "$candidate"
    else
        if [[ ${HES_ALB_DAILY:-0} == 1 ]]; then "$PYTHON" -B hes/scripts/test-yk-daily.py --alb "$candidate"; fi
        tests=(gmu-async-linked scanout-linked refresh-linked fast-present-linked intf-linked frame-sync-linked)
        if [[ ${HES_GMU_YIELD:-0} == 1 ]]; then tests+=(gmu-yield-linked); fi
    fi
    if [[ ${HES_ALB_DAILY:-0} == 1 ]]; then tests+=(ufs-linked cq-linked oryon-linked power-irq-linked); fi
    if [[ ${HES_VM16K:-0} == 1 && ${HES_BALDUR_DESKTOP:-0} == 1 && ${HES_ROOT_STAGE:-0} == 1 ]]; then
        tests+=(vm16k-linked)
    fi
    tests+=(system-power-linked)
    if [[ ${HES_USB_FASTBOOT:-0} == 1 ]]; then tests+=(desktop-reset); fi
    for tt in "${tests[@]}"; do
        "$HES_SHIM_PYTHON" -B "hes/scripts/test-$tt.py" "$candidate/d121-work/kernel.macho"
    done
    if [[ ${HES_YK_DAILY:-0} != 1 ]]; then
        "$PYTHON" -B hes/scripts/test-frame-flow.py "$candidate/d121-work/display/NativeLegacyDisplay.cpp"
    fi
    "$PYTHON" -B hes/scripts/test-panel-cadence.py
} 2>&1 | tee "$candidate/linked.txt"
