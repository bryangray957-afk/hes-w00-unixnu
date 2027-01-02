#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Materialize a hash-pinned Ath12k overlay with shadow include directories.

Copies the component's include trees into a fresh output directory before
applying the reviewed overlay files so quoted includes inside shim/include
and include cannot escape back to unpatched component headers. Neither builds
nor enables the full wireless engine; board lease and teardown owners are absent.
"""
import argparse
import hashlib
import json
import os
from pathlib import Path
import shutil

ROOT = Path(__file__).resolve().parents[1]
OVERLAY = ROOT / "third_party/ath12k-owned-pci"
OVERLAY_SUBDIRS = ("include", "shim", "src")


def _overlay_files(overlay_root):
    found = set()
    for sub in OVERLAY_SUBDIRS:
        base = overlay_root / sub
        if not base.exists():
            continue
        for entry in base.rglob("*"):
            if entry.is_file() or entry.is_symlink():
                found.add(entry.relative_to(overlay_root).as_posix())
    return found


def _copy_shadow_dir(component_root, source_dir, dest_dir):
    for current, dirs, files in os.walk(source_dir, followlinks=False):
        current_path = Path(current)
        for name in dirs + files:
            item = current_path / name
            if item.is_symlink():
                resolved = item.resolve()
                if resolved != component_root and component_root not in resolved.parents:
                    raise ValueError(f"Symlink escapes component root: {item}")
                if resolved.is_dir():
                    raise ValueError(f"Unexpected directory symlink in shadow include tree: {item}")
            if item.is_dir():
                continue
            rel = item.relative_to(source_dir)
            target = dest_dir / rel
            target.parent.mkdir(parents=True, exist_ok=True)
            shutil.copyfile(item.resolve() if item.is_symlink() else item, target)


def prepare(component, destination):
    component, destination = Path(component).resolve(), Path(destination).resolve()
    if destination.exists():
        raise ValueError("Output must be a new directory; existing work is preserved")
    if destination == component or component in destination.parents:
        raise ValueError("Keep the output separate from the component input")
    manifest = json.loads((OVERLAY / "source_manifest.json").read_text())
    expected_files = set(manifest["files"].keys())
    actual_files = _overlay_files(OVERLAY)
    if actual_files != expected_files:
        extra = sorted(actual_files - expected_files)
        missing = sorted(expected_files - actual_files)
        raise ValueError(f"Overlay file set mismatch: extra={extra} missing={missing}")
    for relative, record in manifest["files"].items():
        original, changed = component / relative, OVERLAY / relative
        if hashlib.sha256(original.read_bytes().replace(b"\r\n", b"\n")).hexdigest() != record["source_sha256"]:
            raise ValueError("Unsupported component source: " + relative)
        if hashlib.sha256(changed.read_bytes()).hexdigest() != record["modified_sha256"]:
            raise ValueError("Overlay does not match its manifest: " + relative)
    destination.mkdir(parents=True)
    shadow_dirs = manifest.get("shadow_include_dirs", ["include", "shim/include"])
    for inc_dir in shadow_dirs:
        source_dir = component / inc_dir
        if source_dir.is_dir():
            _copy_shadow_dir(component, source_dir, destination / inc_dir)
    for relative in manifest["files"]:
        target = destination / relative
        target.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(OVERLAY / relative, target)
    (destination / "source_manifest.json").write_text(json.dumps(manifest, indent=2) + "\n")
    return destination


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--component", type=Path, required=True)
    parser.add_argument("--out", type=Path, required=True)
    args = parser.parse_args()
    prepare(args.component, args.out)
    print("Pinned Ath12k overlay and shadow include trees prepared; component unchanged, wireless engine disabled.")


if __name__ == "__main__":
    main()
