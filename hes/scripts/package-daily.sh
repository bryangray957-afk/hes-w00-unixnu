#!/bin/bash
# Internal packaging stage. All inputs and intermediate secrets must be
# confined to one private build. Never handle credentials in shell variables.
set -euo pipefail
source "$(dirname "$0")/../scripts/hes-toolchain.sh"
cd "$(dirname "$0")/../.."
umask 077
ulimit -c 0
work=${HES_DAILY_WORK:?use hes/build-daily.sh}
[[ -d $work && ! -L $work && -O $work ]]
"$PYTHON" -B -c 'import os,stat,sys
s=os.lstat(sys.argv[1])
sys.exit(not (stat.S_ISDIR(s.st_mode) and s.st_uid==os.geteuid() and stat.S_IMODE(s.st_mode)==0o700))' "$work"
[[ ! -e private/.ufs-diag-lock ]]
unset PYTHONOPTIMIZE
export PYTHONDONTWRITEBYTECODE=1
[[ ${HES_EDGE_INPUT:-0} == 0 || ( ${HES_EDGE_INPUT:-0} == 1 && ${HES_ALB_DAILY:-0} == 1 &&
    ${HES_YK_DAILY:-0} == 0 && ${HES_BOOT_MENU:-0} == 0 ) ]] || exit 2
if [[ ${HES_YK_DAILY:-0} == 1 ]]; then
    # Keep YkNyaZ's four-read S1 release, single-job GMU and CPU scanout.
    # The no-island ADT and nonzero HID wire IDs are independent of scanout.
    [[ ${HES_BOOT_MENU:-0} == 0 && ${HES_COMPACT_MENU:-0} == 0 ]]
    export HES_HID_SLOT_IDS=1 HES_UNOCCLUDED=1 HES_INTF_120=0
    export HES_WS_TRIPLE=0 HES_FIXED_REFRESH=0 HES_FRAME_FLOW=0 HES_REGION_SYNC=0
    export HES_EDGE_PRESENT=0 HES_GUARDED_SCANOUT=0 HES_ASYNC_GMU=0
    profile=hes/build-four-reads.sh
else
    export HES_WS_TRIPLE=1 HES_FIXED_REFRESH=1 HES_FRAME_FLOW=1 HES_REGION_SYNC=1
    export HES_EDGE_PRESENT=1 HES_GUARDED_SCANOUT=1 HES_ASYNC_GMU=1
    profile=hes/build-no-notch.sh
fi
export HES_NO_ISLAND=1
export HES_BALDUR_BGRA=0
export HES_UI_POWER=1 HES_RENDER_VERSION=8 HES_DAILY=1
if [[ ${HES_ALB_DAILY:-0} == 1 ]]; then
    export HES_RENDER_VERSION=10 HES_EDGE_INPUT=${HES_EDGE_INPUT:-0}
    # VsgqZt uses just the original UI votes. The FP16 worker only reads
    # the active governor's thermal eligibility and never kicks it.
    export HES_BALDUR_DVFS=0 HES_PANEL_WAKE=0 HES_FRAME_VOTE=0 HES_PRIME_FC=1
    if [[ ${HES_FRAME_BW:-0} == 1 ]]; then
        # The guarded compositor path uses the existing per-latch pressure
        # sampler. A panel transition invalidates its timing immediately.
        export HES_FRAME_VOTE=1 HES_PANEL_WAKE=1
    fi
    if [[ ${HES_A840_GMEM:-0} == 1 ]]; then
        export HES_RENDER_VERSION=11
        if [[ ${HES_QUARTZ_AIR:-0} == 1 ]]; then
            export HES_RENDER_VERSION=12
            if [[ ${HES_BALDUR_DESKTOP:-0} == 1 ]]; then
                # wBHebw: 26C5035r WindowServer rejected full-screen IOSurface
                # imports (TEX 1 44fd). Keep native format negotiation by default.
                export HES_RENDER_VERSION=14
                if [[ ${HES_WS_OVERLAP:-0} == 1 ]]; then export HES_RENDER_VERSION=15; fi
                if [[ ${HES_CLIENT_PRESENT:-0} == 1 ]]; then
                    [[ ${HES_WS_OVERLAP:-0} == 1 && ${HES_GPU_PIPELINE:-1} == 1 ]] || exit 2
                    export HES_RENDER_VERSION=16
                    if [[ ${HES_WS_FENCE:-0} == 1 ]]; then export HES_RENDER_VERSION=17; fi
                    if [[ ${HES_TILE_BOUNDS:-0} == 1 ]]; then export HES_RENDER_VERSION=18; fi
                    if [[ ${HES_UI_PASSES:-0} == 1 ]]; then export HES_RENDER_VERSION=19; fi
                    if [[ ${HES_SLICE_FENCE:-0} == 1 ]]; then export HES_RENDER_VERSION=20; fi
                    if [[ ${HES_PASS_CHAIN:-0} == 1 ]]; then export HES_RENDER_VERSION=21; fi
                    if [[ ${HES_WIDE_PASSES:-0} == 1 ]]; then export HES_RENDER_VERSION=22; fi
                    if [[ ${HES_TURNIP_PASSES:-0} == 1 ]]; then export HES_RENDER_VERSION=23; fi
                    if [[ ${HES_PASS_COST:-0} == 1 ]]; then export HES_RENDER_VERSION=24; fi
                    if [[ ${HES_TILE_ORDER:-0} == 1 ]]; then export HES_RENDER_VERSION=25; fi
                    if [[ ${HES_FETCH_RUNS:-0} == 1 ]]; then export HES_RENDER_VERSION=26; fi
                    if [[ ${HES_ORDERED_PREFIX:-0} == 1 ]]; then export HES_RENDER_VERSION=27; fi
                    if [[ ${HES_SINGLE_RESET:-0} == 1 ]]; then export HES_RENDER_VERSION=28; fi
                    if [[ ${HES_PARALLEL_RESET:-0} == 1 ]]; then export HES_RENDER_VERSION=29; fi
                    if [[ ${HES_READY_TEXTURES:-0} == 1 ]]; then export HES_RENDER_VERSION=30; fi
                    if [[ ${HES_DESKTOP_POOL:-0} == 1 ]]; then export HES_RENDER_VERSION=31; fi
                fi
            fi
        fi
    fi
fi
export HES_GMU_YIELD=${HES_GMU_YIELD:-0}
[[ $HES_GMU_YIELD == 0 || ( $HES_GMU_YIELD == 1 && $HES_ASYNC_GMU == 1 && ${HES_ALB_DAILY:-0} == 1 ) ]] || exit 2
# The ordinary boot chain stages daily Data in hes_large_seed.py as well.
# Making it here lets a standalone build verify it before XNU is linked.
(
    export HES_NATIVE_UI=1 HES_ZH_HANS=1 HES_DISPLAY_RECOVERY=1 HES_TABLET_UI=1
    export HES_READ_METER=1 HES_STAGE_TOUCH=1 HES_HIDPI=0 HES_RETINA_TRIAL=0
    "$PYTHON" -B hes/scripts/hes_large_seed.py
)
if [[ ${HES_EXTERNAL_SEED:-0} == 1 ]]; then
    "$CXX" -std=c++17 -O1 -fsanitize=address,undefined -fno-sanitize-recover=all \
        hes/system/test-external-seed.cpp -o "$work/test-seed"
    "$work/test-seed" "$work/external.dbr" "$work/hes-data.bin" | tee -a "$work/daily-tests.log"
fi
if [[ -n ${HES_RECHECK_LINKED:-} ]]; then
    # Continue a failed post-link check without re-generating or replacing
    # either image. Both must still match the completed preflight manifest.
    [[ $HES_RECHECK_LINKED =~ ^[a-zA-Z0-9]{6}$ && ${HES_REUSE_M6:-0} == 1 && -z ${HES_RECHECK_PREFLIGHT:-} ]]
    candidate="$PWD/private/ufs-active.$HES_RECHECK_LINKED"
    [[ -O $candidate && ! -L $candidate && -f $candidate/release/preflight.txt &&
       ! -e $candidate/external && ! -L $candidate/linked.txt &&
       -f $candidate/d121-work/kernel.macho && $(cat "$candidate/status") == verified ]]
    (cd "$candidate/release" && shasum -a 256 -c SHA256SUMS)
    (cd "$candidate/hes-d121" && shasum -a 256 -c SHA256SUMS)
    cmp "$candidate/hes-d121/hes-w00-d121-debug-v4.img" "$candidate"/release/HES-E9-*-boot_a.img
else
    bash "$profile" | tee "$work/daily-build.out"
    candidate=$(grep -E '^/.*/private/ufs-active\.[[:alnum:]]{6}$' "$work/daily-build.out")
fi
[[ "$candidate" == "$PWD/private/ufs-active."?????? && -f "$candidate/release/preflight.txt" ]]
bash hes/scripts/test-daily-linked.sh "$candidate"
if [[ ${HES_EXTERNAL_SEED:-0} == 1 ]]; then
    mkdir "$candidate/external"
    if [[ ${HES_REUSE_M6:-0} == 1 && ( ${HES_VIDEO:-0} != 1 || ${HES_VIDEO_BOOT:-0} == 1 ) ]]; then
        deployed=$HES_M6_SEED
        cmp "$work/hes-data.bin" "$deployed"
    fi
    cp "$work/hes-data.bin" "$candidate/external/hes-data.bin"
    (cd "$candidate/external" && shasum -a 256 hes-data.bin >SHA256SUMS)
fi
if [[ ${HES_EXTERNAL_ADSP:-0} == 1 ]]; then
    dest="$candidate/external/private/var/firmware/audio"
    mkdir -p "$dest"
    cp "$work/external-adsp/"*.mbn "$dest/"
    (cd "$candidate/external" && shasum -a 256 private/var/firmware/audio/*.mbn >SHA256SUMS)
fi
"$PYTHON" -B hes/scripts/finish-daily.py "$candidate" --trim | tee "$work/readback.log"
if [[ ${HES_REUSE_M6:-0} == 1 ]]; then
    PYTHONPATH=hes/scripts "$PYTHON" -B -c 'import sys,hes_external; from pathlib import Path; hes_external.audit(Path(sys.argv[1]),current=True)' "$candidate" | tee -a "$candidate/linked.txt"
fi
# Keep test summaries alongside the release. Do not retain build inputs,
# provisioning details, compiler diagnostics or any temporary file paths.
if [[ -f "$work/daily-tests.log" ]]; then
    grep -E '^(HES |HD224 ).* OK$' "$work/daily-tests.log" >> "$candidate/linked.txt"
fi
grep -E '^(Verified HES |Guest root-only|Read back|Firmware SDK decoded)' "$work/readback.log" >> "$candidate/linked.txt"
# Keep the audited Android v4 build output intact. No key access or signing.
(cd "$candidate/release" && shasum -a 256 -c SHA256SUMS)
printf 'Unsigned build output for offline testing: %s/release\n' "$candidate"
