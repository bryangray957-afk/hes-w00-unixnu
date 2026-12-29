# Patches

`xnu-12377/series` is empty apart from a comment. Candidates, in the order they will be needed:

| Purpose | Source to port | Notes |
| --- | --- | --- |
| 16 GB bootstrap tables, Oryon MPIDR, WFI, timer | `refs/UniXNU-baldur/patches/xnu/core/0001`–`0006` | Check each against the SoC and arch series first; upstream may already cover it |
| Early console, USB CDC | `refs/UniXNU-baldur/patches/xnu/core/0009` | No UART is known on this tablet |
| Write-combined framebuffer | `refs/UniXNU-baldur/patches/xnu/core/0010` | |
| VM16K | `refs/UniXNU-iceland/patches/xnu-12377/iceland-vm16k.patch` or `refs/UniXNU-baldur/patches/xnu/core/0019-baldur-vm16k.patch` | Rename the macro to `HES_W00_VM16K`. Without this patch the flag in the defconfig has no effect |
| Storage hooks | `refs/UniXNU-baldur/patches/xnu/core/0013` | Only when storage work starts |

Baldur's macOS build applies `patches/pre-os/series` before the OS series, and does not use the SoC series.
This board follows iceland's order (arch, soc, os, device). Baldur patches may therefore need rebasing.

The lafa patches listed here earlier targeted the older Format 1 tree and are no longer the reference.
