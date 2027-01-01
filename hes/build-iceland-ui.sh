#!/bin/bash
# Keep the 28-job Data seed, 4K kernel and display path used by 90VsNs.
# HES_PRIME_FC=0 disables the optional probe. HES_UI_POWER=0 isolates CPU votes.
set -eu
cd "$(dirname "$0")/.."
export HES_ICELAND_DVFS=1 HES_CPU_LOAD=1 HES_INTERACTIVE_CPU=1
export HES_UI_POWER=${HES_UI_POWER:-1} HES_PRIME_FC=${HES_PRIME_FC:-1}
export HES_DRAG_GUARD=${HES_DRAG_GUARD:-1}
exec bash hes/build-app-start.sh
