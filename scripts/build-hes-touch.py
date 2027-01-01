#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Build the HES-W00 (SM8850P) THESCI1500 touchscreen archive (libHesTouch.a)."""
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

ARCHIVE_DIR = Path("build/hes-touch")
ARCHIVE_NAME = "libHesTouch.a"
HID_ABI = "scripts/hid-device-26C5035r.json"

# Merged load/store pairs are not safe on SM8850P device memory.
MMIO_SOURCES = {"HesTouchBoard", "HesTouchDma", "HesButtonsBoard", "HesAppsRsc", "HesAppsGcc"}
MMIO_FLAGS = ["-mllvm", "-aarch64-enable-ldst-opt=false"]


def hid_slots_header(abi: dict) -> str:
    """HesHidSlots.h from the reviewed 26C5035r IOHIDDevice ABI fixture.

    The table is constexpr because HesTouchHid.cpp checks its slots with static_assert, and clang
    does not accept elements of a plain const array there.
    """
    slots = abi["slots"]
    bindings = abi["bindings"]
    diversity = ", ".join(f"{int(value, 16):#06x}" for _, value in slots)
    return (
        "#pragma once\n"
        "#include <stdint.h>\n"
        f'#define HES_HID_METACLASS_VA {int(bindings["__ZN11IOHIDDevice10gMetaClassE"], 16):#x}ULL\n'
        f'#define HES_HID_VTABLE_VA {int(abi["vtable"], 16):#x}ULL\n'
        f'#define HES_HID_C2_VA {int(bindings["__ZN11IOHIDDeviceC2EPK11OSMetaClass"], 16):#x}ULL\n'
        f'#define HES_HID_INSTANCE_SIZE {int(abi["instance_size"], 16):#x}U\n'
        f"#define HES_HID_SLOT_COUNT {len(slots)}U\n"
        f"static constexpr uint16_t hes_hid_slot_diversity[{len(slots)}] = {{ {diversity} }};\n"
    )


def main() -> None:
    device, tree, framework, _ = resolve_context()
    target = load_helper("kernel_target", framework / "scripts/kernel_target.py")

    touch_dir = device / "package/HesTouch"
    geni_spi_dir = framework / "drivers/QcomGeniSpi"
    if not (geni_spi_dir / "GeniSpi.c").is_file():
        raise SystemExit(f"Missing {geni_spi_dir / 'GeniSpi.c'}: initialise the QcomGeniSpi submodule")

    output = tree / ARCHIVE_DIR
    output.mkdir(parents=True, exist_ok=True)
    (output / "HesHidSlots.h").write_text(hid_slots_header(json.loads((device / HID_ABI).read_text())))

    c_rec = load_compile_record(tree, "osfmk/DEVELOPMENT/startup.o.json")
    cpp_rec = load_compile_record(tree, "iokit/DEVELOPMENT/IOPlatformExpert.cpo.json")

    includes = [
        output,
        touch_dir,
        device / "package",
        device / "package/HesSpmi",
        geni_spi_dir,
        tree / ".cache/xnu-work/osfmk",
        tree / ".cache/xnu-work/libkern",
    ]
    sources = [
        geni_spi_dir / "GeniSpi.c",
        touch_dir / "HesTouchProto.c",
        touch_dir / "HesTouchTrack.c",
        touch_dir / "HesButtonsProto.c",
        touch_dir / "HesQcomRpmh.c",
        touch_dir / "HesAppsRscProto.c",
        touch_dir / "HesAppsRsc.cpp",
        touch_dir / "HesAppsGcc.cpp",
        touch_dir / "HesTouchDma.cpp",
        touch_dir / "HesTouchHid.cpp",
        touch_dir / "HesButtonsBoard.cpp",
        touch_dir / "HesTouchBoard.cpp",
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

    coalesce_weak_for_fixup_chains(tree, output, objects, label="hes-touch")
    pack_archive_and_invalidate(tree, output / ARCHIVE_NAME, objects, "hes-touch")
    print(f"HesTouch built from {touch_dir} ({len(objects)} objects)")


if __name__ == "__main__":
    main()
