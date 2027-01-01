#!/bin/bash
# HES-W00, macOS 26C5035r. Build locally. No partition or boot-mode operations.
set -euo pipefail
cd "$(dirname "$0")/.."
umask 077
ulimit -c 0
export PYTHONDONTWRITEBYTECODE=1
export DEVELOPER_DIR=/Applications/Xcode.app/Contents/Developer
export PATH="$PWD/private/bin:/opt/homebrew/opt/llvm/bin:$PATH"
export HES_WIFI_PERSONAL=0 HES_BT_PERSONAL=0 HES_BOOT_MENU=0 UNIXNU_PAGE_SIZE=4096
export HES_EXTERNAL_SEED=0 HES_EXTERNAL_ADSP=0 HES_ALB_DAILY=0 HES_YK_DAILY=0 HES_REUSE_XFK3XM=0 HES_REUSE_M6=0
export HES_EDGE_INPUT=${HES_EDGE_INPUT:-0}
# Keep the post-build checks on the same logical page size as the kernel.
# The boot image and the hardware translation granule stay at 4 KiB.
export HES_VM16K=${HES_VM16K:-1}
[[ $HES_VM16K == 0 || $HES_VM16K == 1 ]] || exit 2
export HES_M5_PACE=0 HES_HD224_165=0
export HES_WS_OVERLAP=0
export HES_CLIENT_PRESENT=0 HES_WS_FENCE=0 HES_QUEUED_SCANOUT=0 HES_TILE_BOUNDS=0 HES_UI_PASSES=0 HES_SLICE_FENCE=0 HES_PASS_CHAIN=0 HES_WIDE_PASSES=0 HES_TURNIP_PASSES=0 HES_PASS_COST=0 HES_TILE_ORDER=0 HES_FETCH_RUNS=0 HES_ORDERED_PREFIX=0 HES_SINGLE_RESET=0 HES_PARALLEL_RESET=0 HES_READY_TEXTURES=0 HES_DESKTOP_POOL=0
export HES_FRAME_BW=0 HES_MOTION_GPU=0 HES_UI_MEMLAT=0
export HES_BLANK_PACE=0
export HES_IDLE_POWER=0 HES_C4=0 HES_LANDSCAPE=0
export HES_BALDUR_SRGB=0
export HES_A840_GMEM=${HES_A840_GMEM:-0}
export HES_QUARTZ_AIR=${HES_QUARTZ_AIR:-0}
export HES_VIDEO=${HES_VIDEO:-0}
export HES_VIDEO_BOOT=${HES_VIDEO_BOOT:-0}
# Keep the v14 renderer and UFS changes independent of its experimental
# clock policy. Daily boots use the VsgqZt balanced governor.
export HES_USB_FASTBOOT=0 HES_UFS_DATA=0 HES_ROOT_STAGE=0
export HES_BALDUR_DESKTOP=0 HES_BALDUR_DVFS=0 HES_PANEL_WAKE=0 HES_FRAME_VOTE=0
export HES_PERF=${HES_PERF:-0}
export HES_DFPS=${HES_DFPS:-0}
export HES_SYNC_PAIR=${HES_SYNC_PAIR:-0}
export HES_GMU_YIELD=${HES_GMU_YIELD:-0}
unset UNIXNU_WIFI_JOIN CCC_OVERRIDE_OPTIONS PYTHONOPTIMIZE HES_COMPACT_MENU
stock=''
unset HES_RECHECK_PREFLIGHT
while (($#)); do
  case "$1" in
    --resume-preflight)
      [[ $# -ge 2 && $2 =~ ^[a-zA-Z0-9]{6}$ && -z ${HES_RECHECK_PREFLIGHT:-} ]] || exit 2
      export HES_RECHECK_PREFLIGHT="$2"
      shift 2 ;;
    --external-seed) export HES_EXTERNAL_SEED=1; shift ;;
    --reuse-m6) export HES_EXTERNAL_SEED=1 HES_REUSE_M6=1 HES_REUSE_XFK3XM=1; shift ;;
    --edge-input) export HES_EDGE_INPUT=1; shift ;;
    --hd224-165) export HES_HD224_165=1; shift ;;
    --m5-pace) export HES_M5_PACE=1; shift ;;
    --ws-overlap) export HES_WS_OVERLAP=1; shift ;;
    --queued-scanout) export HES_WS_OVERLAP=1 HES_CLIENT_PRESENT=1 HES_WS_FENCE=1 HES_QUEUED_SCANOUT=1; shift ;;
    --desktop-pool) export HES_DESKTOP_POOL=1; shift; set -- --ready-textures "$@" ;;
    --ready-textures) export HES_READY_TEXTURES=1; shift; set -- --parallel-reset "$@" ;;
    --parallel-reset) export HES_PARALLEL_RESET=1; shift; set -- --single-reset "$@" ;;
    --single-reset) export HES_SINGLE_RESET=1; shift; set -- --ordered-prefix "$@" ;;
    --tile-bounds|--ui-passes|--slice-fence|--pass-chain|--wide-passes|--turnip-passes|--pass-cost|--tile-order|--fetch-runs|--ordered-prefix)
      export HES_WS_OVERLAP=1 HES_CLIENT_PRESENT=1 HES_WS_FENCE=1 HES_QUEUED_SCANOUT=1 HES_TILE_BOUNDS=1
      if [[ $1 != --tile-bounds ]]; then export HES_UI_PASSES=1; fi
      if [[ $1 == --slice-fence || $1 == --pass-chain || $1 == --wide-passes || $1 == --turnip-passes || $1 == --pass-cost || $1 == --tile-order || $1 == --fetch-runs || $1 == --ordered-prefix ]]; then export HES_SLICE_FENCE=1; fi
      if [[ $1 == --pass-chain || $1 == --wide-passes || $1 == --turnip-passes || $1 == --pass-cost || $1 == --tile-order || $1 == --fetch-runs || $1 == --ordered-prefix ]]; then export HES_PASS_CHAIN=1; fi
      if [[ $1 == --wide-passes || $1 == --turnip-passes || $1 == --pass-cost || $1 == --tile-order || $1 == --fetch-runs || $1 == --ordered-prefix ]]; then export HES_WIDE_PASSES=1; fi
      if [[ $1 == --turnip-passes || $1 == --pass-cost || $1 == --tile-order || $1 == --fetch-runs || $1 == --ordered-prefix ]]; then export HES_TURNIP_PASSES=1; fi
      if [[ $1 == --pass-cost || $1 == --tile-order || $1 == --fetch-runs || $1 == --ordered-prefix ]]; then export HES_PASS_COST=1; fi
      if [[ $1 == --tile-order || $1 == --fetch-runs || $1 == --ordered-prefix ]]; then export HES_TILE_ORDER=1; fi
      if [[ $1 == --fetch-runs || $1 == --ordered-prefix ]]; then export HES_FETCH_RUNS=1; fi
      if [[ $1 == --ordered-prefix ]]; then export HES_ORDERED_PREFIX=1; fi
      shift ;;
    --ws-fence) export HES_WS_OVERLAP=1 HES_CLIENT_PRESENT=1 HES_WS_FENCE=1; shift ;;
    --client-present) export HES_WS_OVERLAP=1 HES_CLIENT_PRESENT=1; shift ;;
    --frame-bandwidth) export HES_FRAME_BW=1; shift ;;
    --motion-gpu) export HES_FRAME_BW=1 HES_MOTION_GPU=1; shift ;;
    --ui-memlat) export HES_FRAME_BW=1 HES_MOTION_GPU=1 HES_UI_MEMLAT=1; shift ;;
    --blank-pace) export HES_BLANK_PACE=1; shift ;;
    --idle-power) export HES_IDLE_POWER=1; shift ;;
    --baldur-c4) export HES_IDLE_POWER=1 HES_C4=1; shift ;;
    --landscape) export HES_LANDSCAPE=1; shift ;;
    --baldur-srgb) export HES_BALDUR_SRGB=1; shift ;;
    --gmem) export HES_A840_GMEM=1; shift ;;
    --quartz-air) export HES_QUARTZ_AIR=1; shift ;;
    --video) export HES_VIDEO=1 HES_VIDEO_BOOT=0 HES_EXTERNAL_SEED=1; shift ;;
    --video-boot) export HES_VIDEO=1 HES_VIDEO_BOOT=1 HES_EXTERNAL_SEED=1; shift ;;
    --perf) export HES_PERF=1; shift ;;
    --dfps) export HES_DFPS=1; shift ;;
    --ufs-data) export HES_UFS_DATA=1; shift ;;
    --root-stage) export HES_ROOT_STAGE=1; shift ;;
    --usb-fastboot) export HES_USB_FASTBOOT=1; shift ;;
    --baldur-desktop) export HES_BALDUR_DESKTOP=1 HES_A840_GMEM=1 HES_QUARTZ_AIR=1 HES_SYNC_PAIR=1; shift ;;
    --sync-pair) export HES_SYNC_PAIR=1; shift ;;
    --gmu-yield) export HES_GMU_YIELD=1; shift ;;
    --external-adsp) export HES_EXTERNAL_ADSP=1; shift ;;
    --personal) export HES_WIFI_PERSONAL=1; shift ;;
    --yk) export HES_YK_DAILY=1; shift ;;
    --reuse-xfk3xm) export HES_REUSE_XFK3XM=1; shift ;;
    --boot-menu) export HES_BOOT_MENU=1; shift ;;
    --stock)
      [[ $# -ge 2 && "$2" =~ ^[[:alnum:]]+$ ]] || exit 2
      export HES_BT_PERSONAL=1; stock=$2; shift 2 ;;
    *) echo 'Usage: bash hes/build-daily.sh [--resume-preflight ID] [--boot-menu | --yk | --edge-input [--m5-pace]] [--gmem [--quartz-air] | --baldur-desktop [--ws-overlap [--client-present [--ws-fence [--queued-scanout | --tile-bounds | --ui-passes | --slice-fence | --pass-chain | --wide-passes | --turnip-passes | --pass-cost | --tile-order | --fetch-runs | --ordered-prefix | --single-reset | --parallel-reset | --ready-textures | --desktop-pool]]] [--frame-bandwidth | --motion-gpu | --ui-memlat] [--blank-pace] [--hd224-165] [--idle-power | --baldur-c4] [--landscape] [--baldur-srgb] [--perf] [--dfps]] [--usb-fastboot] [--ufs-data | --root-stage] [--sync-pair] [--gmu-yield] [--external-adsp | --external-seed | --reuse-m6] [--reuse-xfk3xm] [--personal] [--stock SERIAL]' >&2; exit 2 ;;
  esac
done
if [[ $HES_UI_MEMLAT == 1 && ( $HES_UI_PASSES != 1 || $HES_BLANK_PACE != 1 ) ]]; then
    echo '--ui-memlat requires --ui-passes and --blank-pace' >&2
    exit 2
fi
if [[ $HES_VIDEO_BOOT == 1 && $HES_VIDEO != 1 ]]; then
    echo 'HES_VIDEO_BOOT requires HES_VIDEO=1' >&2
    exit 2
fi
if [[ $HES_VIDEO == 1 && ( $HES_BALDUR_DESKTOP != 1 || $HES_REUSE_M6 != 1 ) ]]; then
    # The M6-derived video seed needs the daily profile and --reuse-m6
    # (the --video seed carries /private/var/firmware/vpu40_2v.mbn).
    echo '--video and --video-boot require --baldur-desktop --reuse-m6 (daily profile)' >&2
    exit 2
fi
if [[ $HES_PERF == 1 && ( $HES_BALDUR_DESKTOP != 1 || $HES_REUSE_M6 != 1 || $HES_MOTION_GPU != 1 ) ]]; then
    echo '--perf requires --baldur-desktop --motion-gpu --reuse-m6' >&2
    exit 2
fi
if [[ $HES_DFPS == 1 && ( $HES_HD224_165 != 1 || $HES_QUEUED_SCANOUT != 1 || $HES_BLANK_PACE != 1 || $HES_BALDUR_DESKTOP != 1 ) ]]; then
    echo '--dfps requires --hd224-165 --queued-scanout --blank-pace --baldur-desktop' >&2
    exit 2
fi
if [[ $HES_HD224_165 == 1 && ( $HES_QUEUED_SCANOUT != 1 || $HES_BLANK_PACE != 1 || $HES_M5_PACE == 1 ) ]]; then
    echo '--hd224-165 requires queued scanout and blank pacing without --m5-pace' >&2
    exit 2
fi
if [[ $HES_MOTION_GPU == 1 && ( $HES_QUEUED_SCANOUT != 1 || $HES_C4 != 1 || $HES_M5_PACE == 1 ) ]]; then
    echo '--motion-gpu requires --queued-scanout --baldur-c4 and native panel timing' >&2
    exit 2
fi
if [[ $HES_LANDSCAPE == 1 && $HES_IDLE_POWER != 1 ]]; then
    echo '--landscape uses the M6 login helper from --idle-power or --baldur-c4' >&2
    exit 2
fi
if [[ $HES_IDLE_POWER == 1 && ( $HES_BLANK_PACE != 1 || $HES_REUSE_M6 != 1 || $HES_EDGE_INPUT != 1 || $HES_FRAME_BW != 1 ) ]]; then
    echo '--idle-power requires --blank-pace --reuse-m6 --edge-input --frame-bandwidth' >&2
    exit 2
fi
if [[ $HES_ROOT_STAGE == 1 ]]; then
    [[ $HES_UFS_DATA == 0 && $HES_BALDUR_DESKTOP == 1 && $HES_REUSE_M6 == 1 && $HES_BOOT_MENU == 0 && $HES_YK_DAILY == 0 ]] || {
        echo '--root-stage requires volatile Data, --reuse-m6 and --baldur-desktop' >&2; exit 2;
    }
fi
if [[ $HES_UFS_DATA == 1 ]]; then
    [[ $HES_BALDUR_DESKTOP == 1 && $HES_REUSE_M6 == 1 && $HES_BOOT_MENU == 0 && $HES_YK_DAILY == 0 ]] || {
        echo '--ufs-data requires the verified HES daily seed (--reuse-m6 --baldur-desktop)' >&2; exit 2;
    }
fi
if [[ $HES_USB_FASTBOOT == 1 ]]; then
    [[ $HES_BALDUR_DESKTOP == 1 && $HES_REUSE_M6 == 1 && ${HES_USB_SSH:-0} == 0 ]] || {
        echo 'USB Fastboot requires the personal Baldur desktop with --reuse-m6 and SSH off.' >&2
        exit 2
    }
    PYTHONPATH=hes/scripts python3.14 -B -c 'from hes_fb_key import pairing; pairing(create=True)'
fi
if [[ ( $HES_FRAME_BW == 1 || $HES_BLANK_PACE == 1 || $HES_BALDUR_SRGB == 1 ) && $HES_WS_OVERLAP != 1 ]]; then
    echo '--frame-bandwidth, --blank-pace and --baldur-srgb require --ws-overlap' >&2
    exit 2
fi
hes_submit_version=15
if [[ $HES_CLIENT_PRESENT == 1 ]]; then hes_submit_version=16; fi
if [[ $HES_WS_FENCE == 1 ]]; then hes_submit_version=17; fi
if [[ $HES_TILE_BOUNDS == 1 ]]; then hes_submit_version=18; fi
if [[ $HES_UI_PASSES == 1 ]]; then hes_submit_version=19; fi
if [[ $HES_SLICE_FENCE == 1 ]]; then hes_submit_version=20; fi
if [[ $HES_PASS_CHAIN == 1 ]]; then hes_submit_version=21; fi
if [[ $HES_WIDE_PASSES == 1 ]]; then hes_submit_version=22; fi
if [[ $HES_TURNIP_PASSES == 1 ]]; then hes_submit_version=23; fi
if [[ $HES_PASS_COST == 1 ]]; then hes_submit_version=24; fi
if [[ $HES_TILE_ORDER == 1 ]]; then hes_submit_version=25; fi
if [[ $HES_FETCH_RUNS == 1 ]]; then hes_submit_version=26; fi
if [[ $HES_ORDERED_PREFIX == 1 ]]; then hes_submit_version=27; fi
if [[ $HES_SINGLE_RESET == 1 ]]; then hes_submit_version=28; fi
if [[ $HES_PARALLEL_RESET == 1 ]]; then hes_submit_version=29; fi
if [[ $HES_READY_TEXTURES == 1 ]]; then hes_submit_version=30; fi
if [[ $HES_DESKTOP_POOL == 1 ]]; then hes_submit_version=31; fi
if [[ $HES_WS_OVERLAP == 1 && ( $HES_BALDUR_DESKTOP != 1 || $HES_EDGE_INPUT != 1 ||
        ${HES_GPU_PIPELINE:-1} != 1 || $HES_GMU_YIELD != 0 || ${HES_BALDUR_DVFS:-0} != 0 ||
        ! -f private/gpu/hes-a840-render-v${hes_submit_version}/hes-baldur.json ) ]]; then
    echo "Requires --edge-input --baldur-desktop, the three-deep pipeline and HES Metal v$hes_submit_version." >&2
    exit 2
fi
if [[ $HES_WS_OVERLAP == 0 && $HES_BALDUR_DESKTOP == 1 && ! -f private/gpu/hes-a840-render-v14/hes-baldur.json ]]; then
    echo 'Missing HES v14 plugin. Build hes/scripts/hes_metal.py with --baldur-desktop first.' >&2
    exit 2
fi
[[ $HES_SYNC_PAIR == 0 || ( $HES_SYNC_PAIR == 1 && $HES_BOOT_MENU == 0 && $HES_YK_DAILY == 0 ) ]] || {
    echo 'Paired FP16 cache sync requires direct boot.' >&2
    exit 2
}
[[ $HES_QUARTZ_AIR == 0 || ( $HES_QUARTZ_AIR == 1 && $HES_A840_GMEM == 1 ) ]] || {
    echo 'QuartzCore AIR requires --gmem.' >&2
    exit 2
}
[[ $HES_GMU_YIELD == 0 || ( $HES_GMU_YIELD == 1 && $HES_BOOT_MENU == 0 && $HES_YK_DAILY == 0 ) ]] || {
    echo 'GMU wait yielding requires the direct-boot daily profile.' >&2
    exit 2
}
[[ $HES_A840_GMEM == 0 || ( $HES_A840_GMEM == 1 && $HES_BOOT_MENU == 0 && $HES_YK_DAILY == 0 ) ]] || {
    echo 'A840 GMEM requires the direct-boot daily profile.' >&2
    exit 2
}
[[ $HES_EDGE_INPUT == 0 || ( $HES_EDGE_INPUT == 1 && $HES_BOOT_MENU == 0 && $HES_YK_DAILY == 0 ) ]] || {
    echo 'Edge input requires the direct-boot daily profile.' >&2
    exit 2
}
if [[ -n ${HES_RECHECK_PREFLIGHT:-} ]]; then
    [[ $HES_REUSE_M6 == 1 && $HES_YK_DAILY == 0 && $HES_BOOT_MENU == 0 ]] || exit 2
    pending="$PWD/private/ufs-active.$HES_RECHECK_PREFLIGHT"
    [[ -f $pending/release/preflight.txt.tmp && ! -e $pending/release/preflight.txt && ! -e $pending/linked.txt ]] ||
        { echo 'Only an unfinished M6 preflight can be resumed.' >&2; exit 2; }
fi
if [[ $HES_M5_PACE == 1 && ( $HES_EDGE_INPUT != 1 || $HES_BALDUR_DESKTOP != 1 ) ]]; then
    echo '--m5-pace requires --edge-input --baldur-desktop' >&2; exit 2
fi
if [[ $HES_YK_DAILY == 1 && $HES_BOOT_MENU == 1 ]]; then
    echo 'YkNyaZ uses quiet direct boot.' >&2; exit 2
fi
if [[ $HES_YK_DAILY == 0 && $HES_BOOT_MENU == 0 ]]; then
    export HES_ALB_DAILY=1
    python3.14 -B hes/scripts/test-yk-daily.py --alb
fi
[[ $HES_EXTERNAL_SEED == 0 || ( $HES_ALB_DAILY == 1 && $HES_EXTERNAL_ADSP == 0 ) ]] || exit 2
[[ $HES_EXTERNAL_ADSP == 0 || $HES_ALB_DAILY == 1 ]] || exit 2
if [[ $HES_REUSE_XFK3XM == 1 ]]; then
    [[ $HES_BOOT_MENU == 0 && $HES_WIFI_PERSONAL == 0 && $HES_BT_PERSONAL == 0 ]] || exit 2
fi
[[ ! -e private/.ufs-diag-lock ]] || { echo 'Another HES build is active.' >&2; exit 1; }
tmp=$(mktemp -d "${TMPDIR:-/tmp}/hes-daily.XXXXXX")
trap 'rm -rf -- "$tmp"' EXIT
export HES_DAILY_WORK
HES_DAILY_WORK=$(cd "$tmp" && pwd -P)
if [[ $HES_WIFI_PERSONAL == 1 ]]; then python3.14 -B hes/daily/network.py; fi
if [[ $HES_BT_PERSONAL == 1 ]]; then python3.14 -B hes/daily/identity.py "$stock"; fi
if [[ $HES_REUSE_XFK3XM == 1 ]]; then
    export HES_WIFI_PERSONAL=1 HES_BT_PERSONAL=1
    python3.14 -B hes/scripts/yk-daily-input.py
fi
python3.14 -B hes/daily/ath12k.py "$HES_DAILY_WORK" > "$tmp/ath.log"
for service in hal bluetooth supplicant;do
    python3.14 -B "hes/daily/$service.py"
done
if [[ ${HES_REUSE_M6:-0} == 1 ]]; then python3.14 -B hes/daily/controls.py;fi
bash hes/scripts/test-daily.sh | tee "$tmp/daily-tests.log"
bash hes/scripts/package-daily.sh
