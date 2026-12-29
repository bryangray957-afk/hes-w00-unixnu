#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Sync the clean-room hes-w00 UEFI overlay into the Mu-Silicium checkout."""
from __future__ import annotations

import os
import sys
from pathlib import Path


def sync_tree(src: Path, dst: Path) -> tuple[int, int]:
    copied = skipped = 0
    for path in sorted(src.rglob("*")):
        if path.is_dir() or "__pycache__" in path.parts:
            continue
        target = dst / path.relative_to(src)
        data = path.read_bytes()
        if target.is_file() and target.read_bytes() == data:
            skipped += 1
            continue
        target.parent.mkdir(parents=True, exist_ok=True)
        target.write_bytes(data)
        copied += 1
    return copied, skipped


def main() -> int:
    uefi_text = os.environ.get("UNIXNU_UEFI", "").strip()
    if not uefi_text:
        print("sync-uefi-hes-w00: UNIXNU_UEFI is not set", file=sys.stderr)
        return 2
    uefi = Path(uefi_text).expanduser().resolve()
    if not (uefi / "build_uefi.py").is_file():
        print(f"sync-uefi-hes-w00: {uefi} is not a Mu-Silicium checkout", file=sys.stderr)
        return 2
    device = Path(os.environ.get("UNIXNU_DEVICE", Path(__file__).resolve().parents[1])).expanduser().resolve()
    overlay = device / "firmware"
    if not (overlay / "Platforms/Honor/hes-w00Pkg/hes-w00.dsc").is_file():
        print(f"sync-uefi-hes-w00: missing hes-w00.dsc under {overlay}", file=sys.stderr)
        return 2

    total_copied = total_skipped = 0
    pairs = [
        (overlay / "Platforms/Honor/hes-w00Pkg", uefi / "Platforms/Honor/hes-w00Pkg"),
        (overlay / "Configs/hes-w00.toml", uefi / "Resources/Configs/hes-w00.toml"),
        (overlay / "BootShim", uefi / "Platforms/Honor/hes-w00Pkg/BootShim"),
    ]
    for src, dst in pairs:
        if not src.exists():
            print(f"sync-uefi-hes-w00: missing overlay input {src}", file=sys.stderr)
            return 2
        if src.is_dir():
            copied, skipped = sync_tree(src, dst)
        else:
            dst.parent.mkdir(parents=True, exist_ok=True)
            data = src.read_bytes()
            if dst.is_file() and dst.read_bytes() == data:
                copied, skipped = 0, 1
            else:
                dst.write_bytes(data)
                copied, skipped = 1, 0
        total_copied += copied
        total_skipped += skipped
        print(f"sync-uefi-hes-w00: {src.relative_to(device)} -> {dst} (copied {copied}, unchanged {skipped})")
    print(f"sync-uefi-hes-w00: overlay in sync (copied {total_copied}, unchanged {total_skipped})")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
