# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Build the HES-W00 DWC3/xHCI probe archive in the resolved UniXNU tree."""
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

ARCHIVE_DIR = Path("build/hes-usb-host")
ARCHIVE_NAME = "libHesUsbHost.a"
XHCI_ABI = "scripts/usb-xhci-26C5035r.json"

# SM8850P device mappings require individual register accesses.
MMIO_SOURCES = {"HesUsbHostBoard", "HesUsbHostXhci", "HesUsbHostApple", "HesHonorUsb"}
MMIO_FLAGS = ["-mllvm", "-aarch64-enable-ldst-opt=false"]


def xhci_slots_header(abi: dict) -> str:
    """Generate HesXhciSlots.h from the reviewed 26C5035r AppleUSBXHCI ABI fixture."""
    slots = abi["slots"]
    bindings = abi["bindings"]
    diversity = ", ".join(f"{int(value, 16):#06x}" for _, value in slots)
    return (
        "#pragma once\n"
        "#include <stdint.h>\n"
        f'#define HES_XHCI_METACLASS_VA {int(bindings["__ZN12AppleUSBXHCI10gMetaClassE"], 16):#x}ULL\n'
        f'#define HES_XHCI_VTABLE_VA {int(abi["vtable"], 16):#x}ULL\n'
        f'#define HES_XHCI_C2_VA {int(bindings["__ZN12AppleUSBXHCIC2EPK11OSMetaClass"], 16):#x}ULL\n'
        f'#define HES_XHCI_INSTANCE_SIZE {int(abi["instance_size"], 16):#x}U\n'
        f"#define HES_XHCI_SLOT_COUNT {len(slots)}U\n"
        f"static constexpr uint16_t hes_xhci_slot_diversity[{len(slots)}] = {{ {diversity} }};\n"
    )


def main() -> None:
    device, tree, framework, _ = resolve_context()
    target = load_helper("kernel_target", framework / "scripts/kernel_target.py")

    host_dir = device / "package/HesUsbHost"
    output = tree / ARCHIVE_DIR
    output.mkdir(parents=True, exist_ok=True)
    (output / "HesXhciSlots.h").write_text(xhci_slots_header(json.loads((device / XHCI_ABI).read_text())))

    c_rec = load_compile_record(tree, "osfmk/DEVELOPMENT/startup.o.json")
    cpp_rec = load_compile_record(tree, "iokit/DEVELOPMENT/IOPlatformExpert.cpo.json")
    bsd_rec = load_compile_record(tree, "bsd/DEVELOPMENT/kern_exec.o.json")
    includes = [
        output,
        host_dir,
        device / "package",
        device / "package/HesSpmi",
        device / "package/HesPower",
        tree / ".cache/xnu-work/osfmk",
        tree / ".cache/xnu-work/libkern",
    ]
    sources = [
        host_dir / "HesUsbHostProto.c",
        host_dir / "HesUcsiProto.c",
        host_dir / "HesUsbHostXhci.c",
        host_dir / "HesUsbHostApple.cpp",
        host_dir / "HesHonorUsb.cpp",
        host_dir / "HesHonorUsbFile.c",
        host_dir / "HesUsbHostBoard.cpp",
    ]

    objects: list[Path] = []
    for path in sources:
        is_c = path.suffix == ".c"
        rec = bsd_rec if path.name == "HesHonorUsbFile.c" else (c_rec if is_c else cpp_rec)
        obj = output / (path.stem + ".o")
        extra = MMIO_FLAGS if path.stem in MMIO_SOURCES else []
        cmd = build_compile_cmd(rec, path, obj, includes, extra, c_only=is_c)
        if path.name == "HesHonorUsbFile.c":
            filtered = []
            skip = False
            for i, word in enumerate(cmd):
                if skip:
                    skip = False
                    continue
                if word == "-include" and i + 1 < len(cmd) and cmd[i + 1].endswith("owner-data-volume.h"):
                    skip = True
                    continue
                filtered.append(word)
            cmd = filtered
        (output / f"{path.stem}.command.json").write_text(json.dumps(cmd, indent=2) + "\n")
        res = subprocess.run(cmd, cwd=rec["directory"], text=True,
                             stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        (output / f"{path.stem}.log").write_text(res.stdout)
        if res.returncode:
            raise SystemExit(f"{path.name} compile failed:\n{res.stdout[-8000:]}")
        target.check_object(obj.read_bytes(), path.name)
        objects.append(obj)

    coalesce_weak_for_fixup_chains(tree, output, objects, label="hes-usb-host")
    pack_archive_and_invalidate(tree, output / ARCHIVE_NAME, objects, "hes-usb-host")
    print(f"HesUsbHost built from {host_dir} ({len(objects)} objects)")


if __name__ == "__main__":
    main()
