#!/bin/bash
cd "$(dirname "$0")/.." || exit 1
set -eu
umask 077
# upo4xS aborted in SkyLight with the format change alone. Keep a control
# and use the complete Iceland pair for the opt-in comparison.
export HES_ICELAND_DISPLAY=${HES_ICELAND_DISPLAY:-${HES_CA_BGRA:-0}}
export HES_AIR_PACK=${HES_AIR_PACK:-1}
# The AIR seed is independent of the experimental CA timing flags.
export HES_ICELAND_CA=${HES_ICELAND_CA:-0}
export HES_GENERIC_DMA=${HES_GENERIC_DMA:-1}
export HES_VM16K=${HES_VM16K:-1}
HES_ISOLATE_DEXT=${HES_ISOLATE_DEXT:-hid} HES_GOODIX=${HES_GOODIX:-1} HES_UFS_WIDE=1 HES_QUIET_BOOT=1 HES_UFS_PIN_ROUTES=1 HES_DOCK_VISIBLE=1 HES_UFS_MCQ=1 HES_UFS_IDLE_OPP=1 HES_DESKTOP_AWAKE=1 HES_STORE_PROBE=1 HES_PERSONA_DIAG=1 HES_DPU=1 HES_AUTO_LOGIN=1 HES_A840_ONLY=1 HES_HWSCHED_RENDER=1 HES_HWSCHED_PROBE=1 HES_PAGE_SIZE=4096 HES_DESKTOP=1 HES_EDGE=${HES_EDGE_INPUT:-0} HES_METAL=1 bash hes/build-hes16.sh
