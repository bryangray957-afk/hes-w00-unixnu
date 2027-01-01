"""Generate one HES board package. Validate selectors before touching the output."""

import os
from pathlib import Path
from uefi import board, console, ramdisk, storage, usb, validate_profile


def prepare(root):
    stages = validate_profile(os.environ)
    uefi = root / "private/silicium"
    dst = uefi / "Platforms/Honor/hesPkg"
    quiet = os.getenv("HES_QUIET_BOOT") == "1"
    menu = os.getenv("HES_BOOT_MENU") == "1"
    daily = os.getenv("HES_DAILY") == "1"
    payload_bytes = 0
    if daily:
        from hes_lzma import reserved_bytes

        payload_bytes = reserved_bytes(True)
        if any(os.getenv(key) == "1" for key in ("HES_YK_DAILY", "HES_ALB_DAILY")):
            mb = (
                38
                if os.getenv("HES_EXTERNAL_SEED") == "1"
                else 48
                if os.getenv("HES_EXTERNAL_ADSP") == "1"
                else 56
            )
            if not quiet or menu or payload_bytes != mb << 20:
                raise ValueError("Unexpected daily payload or menu")
    if menu and not (quiet and daily and os.getenv("HES_DESKTOP") == "1"):
        raise ValueError("Menu requires a quiet desktop build")

    board.install(root, uefi, dst, payload_bytes)
    ramdisk.publish(root, dst, payload_bytes)
    console.install(uefi, dst, quiet, menu)
    ramdisk.decompress(root, dst, menu)
    source, marker = storage.darwin(root, dst)
    if not daily and stages.intersection(range(86, 99)):
        from uefi.legacy import inspect_boot

        inspect_boot(root, dst, source, marker)
    storage.handoff(root, uefi, dst, source)
    if not daily and stages.intersection((125, 127)):
        from uefi.legacy import inspect_ufs

        inspect_ufs(root, source)
    joint = usb.handoff(root, uefi, dst, source)
    if not daily and stages.intersection(range(156, 183)):
        from uefi.legacy import inspect_usb

        inspect_usb(root, dst, source)
    usb.retain(root, dst, source, joint)
    console.select_menu(root, dst, quiet, menu)
    storage.wide_pool(root, dst, joint)


if __name__ == "__main__":
    prepare(Path(__file__).resolve().parents[2])
