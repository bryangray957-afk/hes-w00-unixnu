# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Build the HES-W00 thermal and SOCCP power archive."""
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

ARCHIVE_DIR = Path("build/hes-power")
ARCHIVE_NAME = "libHesPower.a"

# Merged load/store pairs are not safe on SM8850P device memory.
MMIO_SOURCES = {"HesPowerBoard", "HesSleepBoard", "HesSoccpGlink"}
MMIO_FLAGS = ["-mllvm", "-aarch64-enable-ldst-opt=false"]


def main() -> None:
    device, tree, framework, _ = resolve_context()
    target = load_helper("kernel_target", framework / "scripts/kernel_target.py")

    power_dir = device / "package/HesPower"
    output = tree / ARCHIVE_DIR
    output.mkdir(parents=True, exist_ok=True)

    c_rec = load_compile_record(tree, "osfmk/DEVELOPMENT/startup.o.json")
    cpp_rec = load_compile_record(tree, "iokit/DEVELOPMENT/IOPlatformExpert.cpo.json")

    includes = [
        output,
        power_dir,
        device / "package",
        device / "package/BaldurArmCpu",
        device / "package/HesSpmi",
        tree / ".cache/xnu-work/osfmk",
        tree / ".cache/xnu-work/libkern",
    ]
    sources = [
        power_dir / "HesPowerProto.c",
        power_dir / "HesSleepProto.c",
        power_dir / "HesAdspBattProto.c",
        power_dir / "HesBatteryOcv.c",
        power_dir / "HesFanProto.c",
        power_dir / "HesFanHwProto.c",
        power_dir / "HesFanTrialProto.c",
        power_dir / "HesSoccpGlink.c",
        power_dir / "HesPowerBattery.cpp",
        power_dir / "HesPowerBoard.cpp",
        power_dir / "HesSleepBoard.cpp",
    ]

    objects: list[Path] = []
    for path in sources:
        is_c = path.suffix == ".c"
        rec = c_rec if is_c else cpp_rec
        obj = output / (path.stem + ".o")
        extra = MMIO_FLAGS if path.stem in MMIO_SOURCES else []
        cmd = build_compile_cmd(rec, path, obj, includes, extra, c_only=is_c)
        (output / f"{path.stem}.command.json").write_text(json.dumps(cmd, indent=2) + "\n")
        res = subprocess.run(cmd, cwd=rec["directory"], text=True, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        (output / f"{path.stem}.log").write_text(res.stdout)
        if res.returncode:
            raise SystemExit(f"{path.name} compile failed:\n{res.stdout[-8000:]}")
        target.check_object(obj.read_bytes(), path.name)
        objects.append(obj)

    coalesce_weak_for_fixup_chains(tree, output, objects, label="hes-power")
    pack_archive_and_invalidate(tree, output / ARCHIVE_NAME, objects, "hes-power")
    print(f"HesPower built from {power_dir} ({len(objects)} objects)")


if __name__ == "__main__":
    main()
