#!/bin/bash
# Keep the EP0 boot log transport, without the on-screen panel or USB SSH.
set -eu
cd "$(dirname "$0")/.."
export HES_NO_PIXEL_PROBES=1 HES_CPU_SCANOUT=1
export HES_PANEL=0 HES_HEART=0 HES_USB_SSH=0 HES_ICELAND_CA=0
export HES_STAGE_SMALL=1 HES_UI_POWER=1 HES_CPU_LOAD=1 HES_INTERACTIVE_CPU=1
exec bash hes/build-quiet-desktop.sh
