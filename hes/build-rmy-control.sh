#!/bin/bash
set -eu
cd "$(dirname "$0")/.."
# Match rmYQCP touch, storage and power policy. Keep EP0 without SSH or overlays.
export HES_NO_PIXEL_PROBES=1 HES_CPU_SCANOUT=1 HES_RMY_TOUCH=1
export HES_PANEL=0 HES_HEART=0 HES_USB_SSH=0
# Adopt the Iceland display pair and CA pacing flags enabled in NativeMetal v8.
export HES_ICELAND_CA=${HES_ICELAND_CA:-1} HES_ICELAND_DISPLAY=${HES_ICELAND_DISPLAY:-1}
# Small reads stage instead of pinning S1; dyld images align to 16 KiB on 4K.
export HES_STAGE_SMALL=${HES_STAGE_SMALL:-1} HES_DYLD_ALIGN16K=${HES_DYLD_ALIGN16K:-1}
# Enable Iceland-derived CPU/GPU UI frequency voting together.
export HES_UI_POWER=${HES_UI_POWER:-1} HES_CPU_LOAD=${HES_CPU_LOAD:-1} HES_INTERACTIVE_CPU=${HES_INTERACTIVE_CPU:-1}
# Ship the optimized paths without S1/HID-queue timing telemetry.
export HES_S1_DIAG=${HES_S1_DIAG:-0} HES_HID_QUEUE_DIAG=${HES_HID_QUEUE_DIAG:-0}
export HES_CQ_WAIT=${HES_CQ_WAIT:-spin}
export HES_S1_PAIR_RELEASE=${HES_S1_PAIR_RELEASE:-1}
export HES_TOUCH_DIAG=${HES_TOUCH_DIAG:-1} HES_TOUCH_STABILITY=${HES_TOUCH_STABILITY:-1} HES_TOUCH_QUIET_START=${HES_TOUCH_QUIET_START:-1}
export HES_BOOTJOBS=${HES_BOOTJOBS:-1} HES_RENDER_VERSION=${HES_RENDER_VERSION:-8}
exec bash hes/build-quiet-desktop.sh
