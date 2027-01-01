# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Build the HES-W00 WCN7850 Wi-Fi/BT probe and staged firmware archive."""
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

ARCHIVE_DIR = Path("build/hes-wireless")
ARCHIVE_NAME = "libHesWireless.a"

# Merged load/store pairs are not safe on SM8850P device memory.
MMIO_SOURCES = {"HesWcn7850Pcie", "HesWcn7850BtUart", "HesWcn7850Stage", "HesWirelessBoard", "HesHonorWcnPower", "HesHonorWifiLink", "HesHonorWifiLinkProto"}
MMIO_FLAGS = ["-mllvm", "-aarch64-enable-ldst-opt=false"]


def main() -> None:
    device, tree, framework, _ = resolve_context()
    target = load_helper("kernel_target", framework / "scripts/kernel_target.py")

    wireless_dir = device / "package/HesWireless"
    output = tree / ARCHIVE_DIR
    output.mkdir(parents=True, exist_ok=True)

    c_rec = load_compile_record(tree, "osfmk/DEVELOPMENT/startup.o.json")
    cpp_rec = load_compile_record(tree, "iokit/DEVELOPMENT/IOPlatformExpert.cpo.json")

    includes = [
        output,
        wireless_dir,
        device / "package",
        tree / ".cache/xnu-work/osfmk",
        tree / ".cache/xnu-work/libkern",
    ]
    sources = [
        wireless_dir / "HesWcn7850Proto.c",
        wireless_dir / "HesWcn7850Pcie.c",
        wireless_dir / "HesWcn7850BtUart.c",
        wireless_dir / "HesWcn7850Qmi.c",
        wireless_dir / "HesWcn7850Fw.c",
        wireless_dir / "HesWcn7850Transport.c",
        wireless_dir / "HesWcn7850BtFw.c",
        wireless_dir / "HesWcn7850StageProto.c",
        wireless_dir / "HesWcn7850SmmuPlan.c",
        wireless_dir / "HesWcn7850SmmuClaim.cpp",
        wireless_dir / "HesWcn7850Tables.c",
        wireless_dir / "HesOwnedWifiArena.cpp",
        wireless_dir / "HesHonorWifiFirmware.c",
        wireless_dir / "HesHonorWcnPowerProto.c",
        wireless_dir / "HesHonorWcnPower.cpp",
        wireless_dir / "HesHonorWifiLinkProto.c",
        wireless_dir / "HesHonorWifiLink.cpp",
        wireless_dir / "HesWcn7850Stage.cpp",
        wireless_dir / "HesWirelessBoard.cpp",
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

    coalesce_weak_for_fixup_chains(tree, output, objects, label="hes-wireless")
    pack_archive_and_invalidate(tree, output / ARCHIVE_NAME, objects, "hes-wireless")
    print(f"HesWireless built from {wireless_dir} ({len(objects)} objects)")


if __name__ == "__main__":
    main()
