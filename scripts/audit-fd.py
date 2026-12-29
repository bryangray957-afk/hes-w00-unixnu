#!/usr/bin/env python3
"""Refuse a hes-w00 firmware volume containing storage or closed-source vendor DXEs."""
from __future__ import annotations

import argparse
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
PKG = ROOT / "firmware/Platforms/Honor/hes-w00Pkg"
LISTS = [PKG / "Include/DXE.inc", PKG / "Include/APRIORI.inc"]
FVMAIN = ROOT / "out/uefi/FVMAIN.Fv"

FORBIDDEN = {
    "UFSDxe": "programs the UFS controller holding XBL and GPT",
    "SdccDxe": "programs the SD/eMMC controller",
    "ClockDxe": "closed-source clock DXE can cut MDSS/DSI display clocks",
    "PmicDxe": "closed-source PMIC DXE",
    "HALIOMMUDxe": "closed-source IOMMU DXE",
    "TzDxe": "TrustZone calls",
    "ScmDxeCompat": "SCM calls",
    "OplusProject": "vendor project driver",
    "UsbMsdDxe": "USB mass storage class",
    "UsbMassStorageDxe": "USB mass storage class",
    "EmmcDxe": "eMMC block driver",
    "SdDxe": "SD card block driver",
}

INF = re.compile(r"^\s*INF\s+(\S+)")


def active_modules(path: Path):
    for number, line in enumerate(path.read_text(encoding="utf-8", errors="replace").splitlines(), 1):
        stripped = line.strip()
        if stripped.startswith("#"):
            continue
        match = INF.match(stripped)
        if match:
            yield Path(match.group(1)).stem, number


def audit_lists() -> tuple[int, list[tuple[str, Path, int, str]]]:
    findings: list[tuple[str, Path, int, str]] = []
    total = 0
    for path in LISTS:
        if not path.is_file():
            findings.append(("missing", path, 0, "file not found"))
            continue
        for name, number in active_modules(path):
            total += 1
            for fragment, reason in FORBIDDEN.items():
                if fragment in name:
                    findings.append(("forbidden", path, number, f"{name}: {reason}"))
    return total, findings


def audit_volume(fv_path: Path) -> list[tuple[str, str]] | None:
    if not fv_path.is_file():
        return None
    data = fv_path.read_bytes()
    data_ascii_lower = data.lower()
    # Decode UTF-16LE runs (length >= 4 chars) to catch UEFI UI section names
    utf16_runs = re.findall(rb"(?:[ -~]\x00){4,}", data)
    utf16_lower = [run.decode("utf-16le", errors="ignore").lower() for run in utf16_runs]
    found: list[tuple[str, str]] = []
    for fragment, reason in FORBIDDEN.items():
        frag_lower = fragment.lower()
        frag_b = frag_lower.encode("ascii")
        hit_ascii = frag_b in data_ascii_lower
        hit_utf16 = any(frag_lower in s for s in utf16_lower)
        if hit_ascii or hit_utf16:
            enc = "ascii+utf16le" if (hit_ascii and hit_utf16) else ("utf16le" if hit_utf16 else "ascii")
            found.append((f"{fragment} ({enc})", reason))
    return found


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--lists", action="store_true", help="only audit INF lists")
    parser.add_argument("--fv", type=Path, default=FVMAIN, help="path to FVMAIN.Fv to audit")
    args = parser.parse_args()

    total, findings = audit_lists()
    forbidden = [f for f in findings if f[0] == "forbidden"]
    missing = [f for f in findings if f[0] == "missing"]
    print(f"INF lists: {total} modules, {len(forbidden)} forbidden")
    for _, path, number, detail in forbidden:
        print(f"  FAIL {path.name}:{number}  {detail}")
    for _, path, _, detail in missing:
        print(f"  FAIL {path} {detail}")

    vol_fail = False
    if not args.lists:
        fv_path = args.fv.resolve()
        found = audit_volume(fv_path)
        if found is None:
            print(f"  FAIL missing built volume: {fv_path}")
            vol_fail = True
        else:
            print(f"{fv_path.name}: {len(found)} forbidden modules")
            for name, reason in found:
                print(f"  FAIL {name}: {reason}")
                vol_fail = True

    ok = not forbidden and not missing and not vol_fail
    print("AUDIT RESULT:", "PASSED" if ok else "FAILED")
    return 0 if ok else 1


if __name__ == "__main__":
    raise SystemExit(main())
