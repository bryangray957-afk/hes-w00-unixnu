#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Build the HES-W00 (SM8850P) DPU v13.0 Command-Mode OLED + 240Hz + Backlight archive (libHesDpuDisplay.a)."""
from __future__ import annotations

import json
import subprocess
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from baldur_archive_util import (
    build_compile_cmd,
    coalesce_weak_for_fixup_chains,
    load_compile_record,
    load_helper,
    pack_archive_and_invalidate,
    resolve_context,
)

ARCHIVE_DIR = Path("build/hes-dpu-display")
ARCHIVE_NAME = "libHesDpuDisplay.a"


def main() -> None:
    device, tree, framework, _ = resolve_context()
    target = load_helper("kernel_target", framework / "scripts/kernel_target.py")

    output = tree / ARCHIVE_DIR
    output.mkdir(parents=True, exist_ok=True)

    c_rec = load_compile_record(tree, "osfmk/DEVELOPMENT/startup.o.json")
    cpp_rec = load_compile_record(tree, "iokit/DEVELOPMENT/IOPlatformExpert.cpo.json")

    hes_dpu_dir = device / "package/HesDpuDisplay"
    baldur_dpu_dir = device / "package/BaldurDpuDisplay"
    pkg_dir = device / "package"

    includes = [
        hes_dpu_dir,
        baldur_dpu_dir,
        pkg_dir,
        tree / ".cache/xnu-work/osfmk",
        tree / ".cache/xnu-work/libkern",
    ]
    sources = [
        hes_dpu_dir / "HesDpuProto.c",
        hes_dpu_dir / "HesDpu13.cpp",
        hes_dpu_dir / "HesDcsBacklight.cpp",
    ]

    objects: list[Path] = []
    for path in sources:
        is_c = path.suffix == ".c"
        rec = c_rec if is_c else cpp_rec
        obj = output / (path.stem + ".o")
        extra = ["-mllvm", "-aarch64-enable-ldst-opt=false"] if path.stem == "HesDpu13" else []
        cmd = build_compile_cmd(rec, path, obj, includes, extra, c_only=is_c)
        (output / f"{path.stem}.command.json").write_text(json.dumps(cmd, indent=2) + "\n")
        res = subprocess.run(cmd, cwd=rec["directory"], text=True, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        (output / f"{path.stem}.log").write_text(res.stdout)
        if res.returncode:
            raise SystemExit(f"{path.name} compile failed:\n{res.stdout[-8000:]}")
        target.check_object(obj.read_bytes(), path.name)
        objects.append(obj)

    coalesce_weak_for_fixup_chains(tree, output, objects, label="hes-dpu-display")
    pack_archive_and_invalidate(tree, output / ARCHIVE_NAME, objects, "hes-dpu-display")
    print(f"HesDpuDisplay built from {hes_dpu_dir} ({len(objects)} objects)")


if __name__ == "__main__":
    main()
