#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Materialize a hash-pinned PCI overlay without modifying a component checkout.

This only prepares the reviewed PCI files. It neither builds nor enables the
full wireless engine; the board lease and transport shutdown owners are absent.
"""
import argparse
import hashlib
import json
from pathlib import Path
import shutil

ROOT = Path(__file__).resolve().parents[1]
OVERLAY = ROOT / "third_party/ath12k-owned-pci"

def prepare(component, destination):
    component, destination = Path(component).resolve(), Path(destination).resolve()
    if destination.exists():
        raise ValueError("Output must be a new directory; existing work is preserved")
    if destination == component or component in destination.parents:
        raise ValueError("Keep the output separate from the component input")
    manifest = json.loads((OVERLAY / "source_manifest.json").read_text())
    for relative, record in manifest["files"].items():
        original, changed = component / relative, OVERLAY / relative
        if hashlib.sha256(original.read_bytes().replace(b'\r\n', b'\n')).hexdigest() != record["source_sha256"]:
            raise ValueError("Unsupported component source: " + relative)
        if hashlib.sha256(changed.read_bytes()).hexdigest() != record["modified_sha256"]:
            raise ValueError("Overlay does not match its manifest: " + relative)
    destination.mkdir(parents=True)
    for relative in manifest["files"]:
        target = destination / relative
        target.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(OVERLAY / relative, target)
    (destination / "source_manifest.json").write_text(json.dumps(manifest, indent=2)+"\n")
    return destination

def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--component", type=Path, required=True)
    parser.add_argument("--out", type=Path, required=True)
    args = parser.parse_args()
    prepare(args.component, args.out)
    print("Pinned PCI overlay prepared; component unchanged, wireless engine disabled.")

if __name__ == "__main__":
    main()
