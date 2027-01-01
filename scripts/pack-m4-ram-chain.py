#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Assemble Phase-2 RAM-only KernelBL chainloader EFI for HES-W00 (SM8850P).

Modes:
  --adt-only           Compile dts/hes-w00.dts -> hes-w00.dtb and generate hes-w00.adt.
  --phase2-smoke       Build out/m4/hes-chain-p2-smoke.efi (UNXNFAT1 menu + ADT, no kernel).
  --kernel <path>      Build out/m4/hes-chain-m4-kernel.efi (UNXNFAT1 kernel + ADT + menu).
"""
from __future__ import annotations

import argparse
import hashlib
import json
import lzma
import math
import os
import secrets
import shutil
import struct
import subprocess
import sys
import tomllib
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
DEFAULT_UNIXNU = ROOT.parent / "refs" / "UniXNU"
DEFAULT_FD = ROOT / "out" / "uefi" / "SILICIUM_UEFI-phase2-RELEASE.fd"
DEFAULT_OUT_DIR = ROOT / "out" / "m4"

UNXNFAT1_MAGIC = b"UNXNFAT1"
UNXNFAT1_HEADER_SIZE = 24
UNXNFAT1_CHUNK_SIZE = 1024 * 1024
FD_EXPECTED_SIZE = 0x300000
PAYLOAD_MAX_SIZE = 0x07F00000

CLANG_EFI_FLAGS = [
    "--target=aarch64-unknown-windows",
    "-std=c11",
    "-ffreestanding",
    "-fno-stack-protector",
    "-fno-stack-check",
    "-mno-stack-arg-probe",
    "-fno-builtin",
    "-fno-jump-tables",
    "-mgeneral-regs-only",
    "-mbranch-protection=bti",
    "-fshort-wchar",
    "-O2",
    "-Wall",
    "-Wextra",
    "-Werror",
]


def sha256_file(path: Path) -> str:
    h = hashlib.sha256()
    with path.open("rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def run(cmd: list[str], cwd: Path | None = None) -> None:
    print("+", " ".join(str(c) for c in cmd), flush=True)
    subprocess.run([str(c) for c in cmd], cwd=str(cwd) if cwd else None, check=True)


def compile_dtb(out_dtb: Path) -> Path:
    if not shutil.which("dtc"):
        raise SystemExit("ERROR: dtc not found on PATH (run in WSL2/Linux or install device-tree-compiler)")
    out_dtb.parent.mkdir(parents=True, exist_ok=True)
    run([
        "dtc", "-I", "dts", "-O", "dtb",
        "-i", str(ROOT / "soc" / "sm8850" / "dts"),
        "-o", str(out_dtb),
        str(ROOT / "dts" / "hes-w00.dts"),
    ])
    return out_dtb


def load_merged_board(unixnu_dir: Path, work_dir: Path) -> dict:
    sys.path.insert(0, str(unixnu_dir / "scripts"))
    from unixnu import cli as ux_cli  # type: ignore
    from unixnu import config as ux_config  # type: ignore

    ux_out = work_dir / "ux-out"
    ux_out.mkdir(parents=True, exist_ok=True)
    args = ux_cli.parser().parse_args([
        "status", "-D", str(ROOT), "--out", str(ux_out), "--target", "RELEASE",
    ])
    ctx = ux_config.Context(args)
    return ctx.board


def patch_adt_aapl_phandle(adt_bytes: bytes) -> tuple[bytes, int]:
    """Rename `phandle` -> `AAPL,phandle` in Apple Device Tree binary."""
    data = bytearray(adt_bytes)
    changed = 0

    def walk(off: int) -> int:
        nonlocal changed
        n_props, n_children = struct.unpack_from("<II", data, off)
        off += 8
        for _ in range(n_props):
            name = bytes(data[off : off + 32]).split(b"\x00", 1)[0]
            plen = struct.unpack_from("<I", data, off + 32)[0]
            if name == b"phandle":
                data[off : off + 32] = b"AAPL,phandle".ljust(32, b"\x00")
                changed += 1
            off += 36 + ((plen + 3) & ~3)
        for _ in range(n_children):
            off = walk(off)
        return off

    end = walk(0)
    if end != len(data):
        raise SystemExit(f"ERROR: Malformed ADT: walked {end} != {len(data)}")
    return bytes(data), changed


def inspect_adt_summary(adt_bytes: bytes) -> list[str]:
    lines: list[str] = []

    def walk(off: int, depth: int) -> int:
        n_props, n_children = struct.unpack_from("<II", adt_bytes, off)
        off += 8
        props: dict[str, bytes] = {}
        for _ in range(n_props):
            name = adt_bytes[off : off + 32].split(b"\x00", 1)[0].decode("ascii", "replace")
            plen = struct.unpack_from("<I", adt_bytes, off + 32)[0]
            props[name] = adt_bytes[off + 36 : off + 36 + plen]
            off += 36 + ((plen + 3) & ~3)
        node_name = props.get("name", b"?").split(b"\x00", 1)[0].decode("ascii", "replace")
        extras: list[str] = []
        if "compatible" in props:
            compat = [s.decode("ascii", "replace") for s in props["compatible"].split(b"\x00") if s]
            extras.append(f"compat={compat[:3]}")
        if "AAPL,phandle" in props and len(props["AAPL,phandle"]) == 4:
            extras.append(f"AAPL,phandle={struct.unpack('<I', props['AAPL,phandle'])[0]}")
        if "phandle" in props:
            extras.append("WARNING:raw-phandle")
        if "chip-id" in props and len(props["chip-id"]) == 4:
            extras.append(f"chip-id=0x{struct.unpack('<I', props['chip-id'])[0]:x}")
        if "darwinboot-memory-size" in props and len(props["darwinboot-memory-size"]) == 8:
            extras.append(f"owned-mem=0x{struct.unpack('<Q', props['darwinboot-memory-size'])[0]:x}")
        if "kernel-ctrr-to-be-enabled" in props and len(props["kernel-ctrr-to-be-enabled"]) == 4:
            extras.append(f"ctrr={struct.unpack('<I', props['kernel-ctrr-to-be-enabled'])[0]}")
        if "redistributor-stride" in props and len(props["redistributor-stride"]) == 8:
            extras.append(f"gicr-stride=0x{struct.unpack('<Q', props['redistributor-stride'])[0]:x}")
        if depth <= 2:
            suffix = f" ({', '.join(extras)})" if extras else ""
            lines.append(f"{'  ' * depth}/{node_name}{suffix}")
        for _ in range(n_children):
            off = walk(off, depth + 1)
        return off

    walk(0, 0)
    return lines


def generate_adt(
    unixnu_dir: Path,
    dtb_path: Path,
    out_adt: Path,
    unique_chip_id: str,
    work_dir: Path,
    *,
    data: bool = False,
    trust: bool = False,
    addon: bool = False,
    root_policies: bool = False,
) -> Path:
    sys.path.insert(0, str(unixnu_dir / "scripts"))
    from unixnu import devicetree as ux_dt  # type: ignore

    board = load_merged_board(unixnu_dir, work_dir)
    raw_adt = ux_dt.generate(
        dtb_path,
        board,
        unique_chip_id=unique_chip_id,
        data=data,
        trust=trust,
        addon=addon,
        root_policies=root_policies,
    )
    patched_adt, changed = patch_adt_aapl_phandle(raw_adt)
    out_adt.parent.mkdir(parents=True, exist_ok=True)
    out_adt.write_bytes(patched_adt)
    print(f"[+] ADT generated: {out_adt} ({len(patched_adt)} B, AAPL,phandle patched={changed})")
    for line in inspect_adt_summary(patched_adt):
        print("   ", line)
    return out_adt


def prepare_raw_macho_kernel(kernel_path: Path, work_dir: Path) -> Path:
    """Return a raw uncompressed little-endian 64-bit Mach-O kernel for DarwinBoot."""
    data = kernel_path.read_bytes()
    if len(data) >= 13 and data[0] == 0x5D:
        raw = lzma.decompress(data, format=lzma.FORMAT_ALONE)
        raw_path = work_dir / "kernel.macho.raw"
        raw_path.write_bytes(raw)
        print(f"[*] Decompressed LZMA-alone kernel: {len(data)} B -> {len(raw)} B ({len(raw):#x})")
    elif data[:4] == b"\xcf\xfa\xed\xfe":
        raw = data
        raw_path = kernel_path
        print(f"[*] Raw Mach-O kernel: {len(raw)} B ({len(raw):#x})")
    else:
        raise SystemExit(f"ERROR: unrecognized kernel format ({kernel_path}, magic={data[:8].hex()})")

    if len(raw) < 32:
        raise SystemExit(f"ERROR: kernel Mach-O too small ({len(raw)} B)")
    magic, cputype, _cpusubtype, filetype = struct.unpack_from("<IIII", raw, 0)
    if magic != 0xFEEDFACF or cputype != 0x0100000C or filetype not in (2, 12):
        raise SystemExit(
            f"ERROR: invalid Mach-O header for DarwinBoot: magic={magic:#x} cputype={cputype:#x} filetype={filetype}"
        )
    print(
        f"[+] Verified raw Mach-O kernel: {raw_path.name} ({len(raw)} B, filetype={filetype}, "
        f"sha256={sha256_file(raw_path)})"
    )
    return raw_path


def verify_unxnfat1_chunk0(packed_path: Path) -> None:
    """Confirm UNXNFAT1 header and chunk 0 decompress to a valid FAT boot sector."""
    blob = packed_path.read_bytes()
    if blob[:8] != UNXNFAT1_MAGIC:
        raise SystemExit("ERROR: UNXNFAT1 magic mismatch")
    logical_size, chunk_size, chunk_count = struct.unpack_from("<QII", blob, 8)
    if logical_size == 0 or chunk_size != UNXNFAT1_CHUNK_SIZE or chunk_count == 0:
        raise SystemExit(
            f"ERROR: invalid UNXNFAT1 header: logical={logical_size} chunk={chunk_size} count={chunk_count}"
        )
    off0, len0 = struct.unpack_from("<II", blob, UNXNFAT1_HEADER_SIZE)
    chunk0 = lzma.decompress(blob[off0 : off0 + len0], format=lzma.FORMAT_ALONE)
    if len(chunk0) < 512 or chunk0[510:512] != b"\x55\xaa":
        raise SystemExit(f"ERROR: UNXNFAT1 chunk 0 missing FAT 0x55AA signature (got {chunk0[510:512].hex()})")
    print(f"[+] Verified UNXNFAT1 chunk 0: FAT boot signature 0x55AA OK ({len(chunk0)} B)")


def verify_fat_kernel_magic(fat_path: Path, work_dir: Path) -> None:
    """Extract Payloads/kernel.macho back from FAT32 and verify raw 0xfeedfacf magic."""
    check_path = work_dir / "_verify_kernel.macho"
    check_path.unlink(missing_ok=True)
    try:
        run(["mcopy", "-i", str(fat_path), "::/EFI/UniXNU/Payloads/kernel.macho", str(check_path)])
        hdr = check_path.read_bytes()[:32]
        if len(hdr) < 32:
            raise SystemExit(f"ERROR: staged kernel.macho too short ({len(hdr)} B)")
        magic, _cpu, _sub, filetype = struct.unpack_from("<IIII", hdr, 0)
        if magic != 0xFEEDFACF or filetype not in (2, 12):
            raise SystemExit(f"ERROR: staged kernel.macho invalid magic={magic:#x} filetype={filetype}")
        print(
            f"[+] Verified FAT32 kernel.macho: {check_path.stat().st_size} B, "
            f"magic={magic:#x}, filetype={filetype}"
        )
    finally:
        check_path.unlink(missing_ok=True)


def pack_unxnfat1(raw_fat: Path, out_packed: Path) -> Path:
    """Compress a FAT32 image into UNXNFAT1 (1 MiB LZMA-alone chunks, 512B padded)."""
    raw = raw_fat.read_bytes()
    logical_size = len(raw)
    if logical_size == 0 or (logical_size % 512) != 0:
        raise SystemExit(f"ERROR: FAT32 size must be a positive multiple of 512 (got {logical_size})")
    chunk_count = (logical_size + UNXNFAT1_CHUNK_SIZE - 1) // UNXNFAT1_CHUNK_SIZE
    table_size = UNXNFAT1_HEADER_SIZE + chunk_count * 8
    chunks: list[bytes] = []
    entries: list[tuple[int, int]] = []
    offset = table_size
    for idx in range(chunk_count):
        plain = raw[idx * UNXNFAT1_CHUNK_SIZE : (idx + 1) * UNXNFAT1_CHUNK_SIZE]
        comp = bytearray(lzma.compress(plain, format=lzma.FORMAT_ALONE, preset=3))
        if len(comp) < 13 or comp[0] != 0x5D:
            raise SystemExit("ERROR: unexpected LZMA-alone output header")
        # EDK2 LzmaUefiDecompress requires explicit 64-bit uncompressed size.
        comp[5:13] = struct.pack("<Q", len(plain))
        comp_b = bytes(comp)
        chunks.append(comp_b)
        entries.append((offset, len(comp_b)))
        offset += len(comp_b)

    buf = bytearray()
    buf += UNXNFAT1_MAGIC
    buf += struct.pack("<QII", logical_size, UNXNFAT1_CHUNK_SIZE, chunk_count)
    for off, ln in entries:
        buf += struct.pack("<II", off, ln)
    for comp_b in chunks:
        buf += comp_b
    rem = len(buf) % 512
    if rem:
        buf += b"\x00" * (512 - rem)

    out_packed.parent.mkdir(parents=True, exist_ok=True)
    out_packed.write_bytes(bytes(buf))
    print(f"[+] UNXNFAT1 packed: {raw_fat.name} ({logical_size} B) -> {out_packed.name} ({len(buf)} B, {chunk_count} chunks)")
    verify_unxnfat1_chunk0(out_packed)
    return out_packed


def build_fat32_image(
    out_fat: Path,
    size_mib: int,
    toml_text: str,
    files: dict[str, Path],
) -> Path:
    if size_mib < 36:
        raise SystemExit(f"ERROR: FAT32 requires size_mib >= 36 (got {size_mib})")
    for tool_name in ("mformat", "mmd", "mcopy"):
        if not shutil.which(tool_name):
            raise SystemExit(f"ERROR: {tool_name} not found on PATH (install mtools)")

    out_fat.parent.mkdir(parents=True, exist_ok=True)
    out_fat.unlink(missing_ok=True)
    with out_fat.open("wb") as f:
        f.truncate(size_mib * 1024 * 1024)

    stage_dir = out_fat.parent / "_fat_stage"
    shutil.rmtree(stage_dir, ignore_errors=True)
    stage_dir.mkdir(parents=True, exist_ok=True)
    try:
        toml_path = stage_dir / "unixnu.toml"
        toml_path.write_text(toml_text, encoding="utf-8")
        run(["mformat", "-F", "-i", str(out_fat), "-v", "UNIXNUHES", "::"])
        run(["mmd", "-i", str(out_fat), "::/EFI"])
        run(["mmd", "-i", str(out_fat), "::/EFI/UniXNU"])
        run(["mmd", "-i", str(out_fat), "::/EFI/UniXNU/Payloads"])
        run(["mcopy", "-i", str(out_fat), str(toml_path), "::/EFI/UniXNU/unixnu.toml"])
        for dest_name, src_path in files.items():
            run(["mcopy", "-i", str(out_fat), str(src_path), f"::/EFI/UniXNU/Payloads/{dest_name}"])
        run(["mdir", "-i", str(out_fat), "::/EFI/UniXNU", "::/EFI/UniXNU/Payloads"])
    finally:
        shutil.rmtree(stage_dir, ignore_errors=True)
    return out_fat


def build_chain_p2_efi(fd_path: Path, payload_path: Path, out_efi: Path, work_dir: Path) -> Path:
    for tool_name in ("clang", "lld-link"):
        if not shutil.which(tool_name):
            raise SystemExit(f"ERROR: {tool_name} not found on PATH (run inside WSL2/Linux)")

    fd_size = fd_path.stat().st_size
    pl_size = payload_path.stat().st_size
    if fd_size != FD_EXPECTED_SIZE:
        raise SystemExit(f"ERROR: FD size mismatch: {fd_size} != {FD_EXPECTED_SIZE:#x}")
    if pl_size == 0 or (pl_size % 512) != 0 or pl_size > PAYLOAD_MAX_SIZE:
        raise SystemExit(f"ERROR: payload size out of bounds: {pl_size} (max {PAYLOAD_MAX_SIZE:#x}, 512B aligned)")

    stage_dir = work_dir / "_chain_stage"
    shutil.rmtree(stage_dir, ignore_errors=True)
    stage_dir.mkdir(parents=True, exist_ok=True)
    try:
        shutil.copy2(fd_path, stage_dir / "uefi-phase2.fd")
        shutil.copy2(payload_path, stage_dir / "payload.bin")

        probe_dir = ROOT / "probe"
        c_obj = stage_dir / "hes_chain_p2.obj"
        s_obj = stage_dir / "hes_chain_p2_blob.obj"

        run(["clang", *CLANG_EFI_FLAGS, "-c", str(probe_dir / "hes_chain_p2.c"), "-o", str(c_obj)])
        run([
            "clang", "--target=aarch64-unknown-windows",
            "-c", str(probe_dir / "hes_chain_p2_blob.S"),
            "-o", str(s_obj),
        ], cwd=stage_dir)

        out_efi.parent.mkdir(parents=True, exist_ok=True)
        run([
            "lld-link",
            "/subsystem:efi_application",
            "/nodefaultlib",
            "/entry:efi_main",
            "/machine:arm64",
            f"/out:{out_efi}",
            str(c_obj),
            str(s_obj),
        ])
    finally:
        shutil.rmtree(stage_dir, ignore_errors=True)

    print(f"[+] Built {out_efi} ({out_efi.stat().st_size} B, sha256={sha256_file(out_efi)})")
    audit_script = ROOT / "probe" / "audit-probe.py"
    if audit_script.is_file():
        run([sys.executable, str(audit_script), str(out_efi)])
    return out_efi


def read_board_kernel_args() -> str:
    board = tomllib.loads((ROOT / "board.toml").read_text(encoding="utf-8"))
    args = board.get("payload", {}).get("kernel_args", [])
    return " ".join(str(a) for a in args)


def replace_tokens(base_str: str, overrides: dict[str, str], *, drop: frozenset[str] = frozenset()) -> str:
    out_toks: list[str] = []
    seen: set[str] = set()
    for tok in base_str.split():
        key = tok.split("=", 1)[0]
        if key in drop:
            continue
        if key in overrides:
            if key not in seen:
                out_toks.append(f"{key}={overrides[key]}")
                seen.add(key)
        else:
            out_toks.append(tok)
    for key, val in overrides.items():
        if key not in seen and key not in drop:
            out_toks.append(f"{key}={val}")
    return " ".join(out_toks)


def daily_check_args(base_str: str) -> str:
    # Joint acceptance only: no active fan or unverified peripheral writes.
    overrides = {
        "hes-touch": "3", "hes-touch-wake": "0",
        "hes-usb-cdc": "0", "hes-usb-host": "3",
        "hes-power": "3", "hes-batt-ocv": "1",
        "hes-pwr-sleep": "2", "hes-fan": "1",
    }
    # Absent options already default off. Neutralize explicit experimental
    # settings inherited from extra-args without adding unnecessary tokens.
    keys = {t.split("=", 1)[0] for t in base_str.split()}
    for key in ("hes-wifi", "hes-bt", "hes-haptics", "hes-audio-probe",
                "hes-camera", "hes-flash", "hes-fan-test-pct", "hes-batt-oem", "hes-usb-ss"):
        if key in keys:
            overrides[key] = "0"
    # stderr-log only mirrors userspace fd2 to the debug console; with CDC
    # disabled this diagnostic can be omitted to fit the 1023-byte limit.
    return replace_tokens(base_str, overrides, drop=frozenset({"stderr-log"}))


def usb3_check_args(base_str: str) -> str:
    # The fan defaults off. Omit its read-only telemetry token so the full
    # USB3 acceptance profile still fits DarwinBoot's fixed command line.
    return replace_tokens(daily_check_args(base_str), {"hes-usb-ss": "1"},
                          drop=frozenset({"hes-fan"}))


def fan_trial_args(base_str: str) -> str:
    overrides = {"hes-touch": "3", "hes-touch-wake": "0", "hes-usb-cdc": "2",
                 "hes-power": "1", "hes-fan": "3", "hes-fan-test-pct": "30"}
    keys = {t.split("=", 1)[0] for t in base_str.split()}
    for key in ("hes-usb-host", "hes-usb-ss", "hes-batt-ocv", "hes-batt-oem", "hes-pwr-sleep", "hes-wifi", "hes-bt",
                "hes-haptics", "hes-audio-probe", "hes-camera", "hes-flash"):
        if key in keys:
            overrides[key] = "0"
    if "hes-fan-ppr" in keys:
        overrides["hes-fan-ppr"] = "2"
    return replace_tokens(base_str, overrides, drop=frozenset({"stderr-log"}))


def fan_full_trial_args(base_str: str) -> str:
    return replace_tokens(fan_trial_args(base_str), {"hes-fan-test-pct": "100"})


def fan_automatic_args(base_str: str) -> str:
    # Separate opt-in owner. Keep CDC and the full thermal sweep, with no
    # fixed duty floor, radios, host, lamp or deep-sleep worker enabled.
    result = replace_tokens(fan_trial_args(base_str), {"hes-fan": "4"},
                            drop=frozenset({"hes-fan-test-pct"}))
    if any(t.split("=", 1)[0] == "honorwifi" for t in result.split()):
        result = replace_tokens(result, {"honorwifi": "0"})
    return result


def validate_kernel_menu(toml_text: str) -> tuple[int, str, int]:
    parsed = tomllib.loads(toml_text)
    entries = parsed.get("entry", [])
    ids = [entry["id"] for entry in entries]
    if len(set(ids)) != len(ids):
        raise SystemExit("ERROR: duplicate menu entry ID")
    default = parsed.get("boot", {}).get("default")
    if default not in ids:
        raise SystemExit(f"ERROR: default entry '{default}' is not present in this menu")
    count, longest_id, longest = 0, "", 0
    for entry in entries:
        if "args" not in entry:
            continue
        eid = entry["id"]
        try:
            size = len(entry["args"].encode("ascii"))
        except UnicodeEncodeError as exc:
            raise SystemExit(f"ERROR: entry '{eid}' boot-args contains non-ASCII characters: {exc}") from exc
        if size > 1023:
            raise SystemExit(f"ERROR: entry '{eid}' boot-args is {size} B (> 1023 B DarwinBoot CommandLine limit)")
        count += 1
        if size > longest:
            longest_id, longest = eid, size
    return count, longest_id, longest


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--unixnu", type=Path, default=DEFAULT_UNIXNU, help="Path to UniXNU checkout")
    ap.add_argument("--fd", type=Path, default=DEFAULT_FD, help="Path to SILICIUM_UEFI-phase2-RELEASE.fd")
    ap.add_argument("--out-dir", type=Path, default=DEFAULT_OUT_DIR, help="Output directory")
    ap.add_argument("--unique-chip-id", default="", help="16-hex-digit platform seed")
    ap.add_argument("--adt-only", action="store_true", help="Only compile DTB and generate ADT")
    ap.add_argument("--phase2-smoke", action="store_true", help="Build Phase-2 RAM-only smoke EFI (no kernel)")
    ap.add_argument("--kernel", type=Path, help="Path to kernel.macho or kernel.macho.lzma")
    ap.add_argument("--payload-mib", type=int, default=40, help="FAT32 volume size in MiB (>= 36)")
    ap.add_argument("--timeout", type=int, default=5, help="UniXNU menu auto-boot timeout in seconds")
    ap.add_argument("--raw-fat", action="store_true", help="Embed raw FAT32 instead of UNXNFAT1")
    ap.add_argument("--extra-args", default="", help="Extra kernel boot-args appended to board.toml args")
    ap.add_argument("--vroot", type=Path, help="Optional VROOTB01 root-policies bundle (Payloads/kernel.macho.vroot)")
    ap.add_argument("--trustcache", type=Path, help="Optional trustcache bundle (Payloads/kernel.macho.trustcache)")
    ap.add_argument("--gpuaddon", type=Path, help="Optional NGPUADD2 bundle (Payloads/kernel.macho.gpuaddon)")
    ap.add_argument("--data-ramdisk", type=Path, help="Optional Data seed (Payloads/scratch-data.img)")
    ap.add_argument("--stage4a", action="store_true", help="Emit Stage 4A dual-mode GPU menu (Adreno 840v2 default + SoftMetal fallback)")
    ap.add_argument("--stage4b", action="store_true", help="Emit Stage 4B DPU 13.0 240Hz menu (portrait zero-copy, landscape, 120Hz safe, GOP fallback)")
    ap.add_argument("--stage4c", action="store_true", help="Emit Stage 4C.2 touch and power bring-up menu")
    ap.add_argument("--daily-check", action="store_true", help="With --stage4c, add Host + OCV + display off/on joint acceptance (fan read-only)")
    ap.add_argument("--usb3-check", action="store_true", help="With --stage4c, add pinned Honor USB3 host acceptance with local QMP tuning (fan off)")
    ap.add_argument("--fan-trial", action="store_true", help="With --stage4c, add an explicit 30-percent, about-five-second fan one-shot after 60 seconds (CDC on)")
    ap.add_argument("--fan-full-trial", action="store_true", help="With --stage4c, add an explicit 100-percent, about-three-second fan one-shot after 60 seconds (CDC on)")
    ap.add_argument("--fan-auto", action="store_true", help="With --stage4c, add an opt-in automatic thermal fan candidate (CDC on, host and radios off)")
    ap.add_argument(
        "--default-entry",
        default="xnu",
        choices=["xnu", "xnu-init", "xnu-console", "xnu-1cpu", "xnu-soft", "xnu-land", "xnu-120", "xnu-gop", "xnu-t2", "xnu-t3", "xnu-t3-land", "xnu-notouch", "xnu-t3-s1-120", "xnu-t3-s2-120", "xnu-t3-s2-sync", "xnu-t3-land-120", "xnu-t3-gop", "xnu-t3-240", "xnu-p1", "xnu-p2", "xnu-p3", "xnu-p3o", "xnu-p3g", "xnu-s1", "xnu-f1", "xnu-f2", "xnu-f3", "xnu-f4", "xnu-fauto", "xnu-u1", "xnu-u2", "xnu-u3", "xnu-u3c", "xnu-u4", "xnu-a1", "xnu-a3", "xnu-w1", "xnu-w3", "xnu-c1", "xnu-c3", "xnu-daily-check"],
        help="Default menu entry ID",
    )
    ap.add_argument("--out-name", default="hes-chain-m4-kernel.efi", help="Output EFI filename under --out-dir")
    args = ap.parse_args()

    mode_count = sum([bool(args.adt_only), bool(args.phase2_smoke), bool(args.kernel)])
    if mode_count != 1:
        raise SystemExit("ERROR: specify exactly one of --adt-only, --phase2-smoke, or --kernel <path>")
    if sum([bool(args.stage4a), bool(args.stage4b), bool(args.stage4c)]) > 1:
        raise SystemExit("ERROR: --stage4a, --stage4b, and --stage4c are mutually exclusive")
    if args.daily_check and (not args.stage4c or not args.kernel):
        raise SystemExit("ERROR: --daily-check requires --stage4c and --kernel")
    if args.default_entry == "xnu-daily-check" and not args.daily_check:
        raise SystemExit("ERROR: xnu-daily-check requires --daily-check")
    if args.usb3_check and (not args.stage4c or not args.kernel):
        raise SystemExit("ERROR: --usb3-check requires --stage4c and --kernel")
    if args.default_entry == "xnu-u4" and not args.usb3_check:
        raise SystemExit("ERROR: xnu-u4 requires --usb3-check")
    if args.fan_trial and (not args.stage4c or not args.kernel):
        raise SystemExit("ERROR: --fan-trial requires --stage4c and --kernel")
    if args.default_entry == "xnu-f3" and not args.fan_trial:
        raise SystemExit("ERROR: xnu-f3 requires --fan-trial")
    if args.fan_full_trial and (not args.stage4c or not args.kernel):
        raise SystemExit("ERROR: --fan-full-trial requires --stage4c and --kernel")
    if args.default_entry == "xnu-f4" and not args.fan_full_trial:
        raise SystemExit("ERROR: xnu-f4 requires --fan-full-trial")
    if args.fan_auto and (not args.stage4c or not args.kernel):
        raise SystemExit("ERROR: --fan-auto requires --stage4c and --kernel")
    if args.default_entry == "xnu-fauto" and not args.fan_auto:
        raise SystemExit("ERROR: xnu-fauto requires --fan-auto")

    chip_id = args.unique_chip_id.strip() or os.environ.get("UNIXNU_UNIQUE_CHIP_ID", "").strip()
    if not chip_id:
        chip_id = secrets.token_hex(8)
        print(f"[*] Generated ephemeral platform seed (non-persisted): {chip_id[:4]}...{chip_id[-4:]}")
    if len(chip_id) != 16 or not all(c in "0123456789abcdefABCDEF" for c in chip_id) or chip_id == "0" * 16:
        raise SystemExit("ERROR: --unique-chip-id must be 16 non-zero hex characters")

    out_dir = args.out_dir.resolve()
    out_dir.mkdir(parents=True, exist_ok=True)
    work_dir = out_dir / "_work"
    work_dir.mkdir(parents=True, exist_ok=True)

    dtb_path = compile_dtb(out_dir / "hes-w00.dtb")
    adt_path = generate_adt(
        args.unixnu.resolve(),
        dtb_path,
        out_dir / "hes-w00.adt",
        chip_id,
        work_dir,
        data=bool(args.data_ramdisk),
        trust=bool(args.trustcache),
        addon=bool(args.gpuaddon),
        root_policies=bool(args.vroot),
    )

    if args.adt_only:
        manifest = {
            "mode": "adt-only",
            "dtb": dtb_path.name,
            "dtb_sha256": sha256_file(dtb_path),
            "adt": adt_path.name,
            "adt_sha256": sha256_file(adt_path),
        }
        (out_dir / "adt-manifest.json").write_text(json.dumps(manifest, indent=2) + "\n", encoding="utf-8")
        return 0

    fd_path = args.fd.resolve()
    if not fd_path.is_file():
        raise SystemExit(f"ERROR: Phase-2 FD missing: {fd_path} (build with HES_PHASE=2 bash scripts/build-uefi.sh RELEASE)")

    if args.phase2_smoke:
        toml_text = "\n".join([
            "version = 1",
            "[boot]",
            "timeout = -1",
            'default = "reset"',
            "[ui]",
            'title = "Honor WIN Tablet (HES-W00) UniXNU Phase 2 Smoke"',
            "[kits]",
            "autoload = false",
            "",
            "[[entry]]",
            'id = "reset"',
            'title = "Restart Device"',
            'type = "action"',
            'action = "reset"',
            "",
            "[[entry]]",
            'id = "shutdown"',
            'title = "Power Off"',
            'type = "action"',
            'action = "shutdown"',
            "",
        ])
        fat_path = work_dir / "hes-phase2-smoke.fat32"
        build_fat32_image(fat_path, 36, toml_text, {"hes-w00.adt": adt_path})
        payload_path = fat_path if args.raw_fat else pack_unxnfat1(fat_path, work_dir / "hes-phase2-smoke.unxnfat1")
        out_efi = out_dir / "hes-chain-p2-smoke.efi"
        build_chain_p2_efi(fd_path, payload_path, out_efi, work_dir)
        return 0

    kernel_in = prepare_raw_macho_kernel(args.kernel.resolve(), work_dir)
    boot_args = read_board_kernel_args()
    if args.extra_args.strip():
        boot_args = (boot_args + " " + args.extra_args.strip()).strip()
    print(f"[*] kernel boot-args ({len(boot_args)} B): {boot_args}")

    extra_files: dict[str, Path] = {}
    for flag_val, dest_name in (
        (args.vroot, "kernel.macho.vroot"),
        (args.trustcache, "kernel.macho.trustcache"),
        (args.gpuaddon, "kernel.macho.gpuaddon"),
        (args.data_ramdisk, "scratch-data.img"),
    ):
        if flag_val is not None:
            p = flag_val.resolve()
            if not p.is_file():
                raise SystemExit(f"ERROR: missing payload input for {dest_name}: {p}")
            extra_files[dest_name] = p

    total_payload_bytes = kernel_in.stat().st_size + adt_path.stat().st_size + sum(p.stat().st_size for p in extra_files.values())
    needed_mib = int(math.ceil(total_payload_bytes / (1024 * 1024))) + 16
    payload_mib = max(36, args.payload_mib, needed_mib)
    smp_remove = {"smp=1", "smp-gic=1", "armcpu-self-ipi=1", "armcpu-edge=1"}
    fallback_tokens: list[str] = []
    for tok in boot_args.split():
        if tok in smp_remove:
            continue
        if tok.startswith("cpus="):
            fallback_tokens.append("cpus=1")
        else:
            fallback_tokens.append(tok)
    if not any(t.startswith("cpus=") for t in fallback_tokens):
        fallback_tokens.append("cpus=1")
    fallback_args = " ".join(fallback_tokens)
    console_tokens = ["hes-early-console=1" if t == "hes-early-console=0" else t for t in boot_args.split()]
    if not any(t.startswith("hes-early-console=") for t in console_tokens):
        console_tokens.append("hes-early-console=1")
    console_args = " ".join(console_tokens)
    initrd_line = ['initrd = "Payloads/scratch-data.img"'] if args.data_ramdisk else []
    if args.stage4c:
        t1_args = replace_tokens(boot_args, {
            "dpu-scanout": "2", "dpu-vblank": "1", "dpu-hz": "185", "backlight": "1", "vsync": "185",
            "hes-touch": "1", "hes-touch-wake": "1",
        })
        t2_args = replace_tokens(boot_args, {
            "dpu-scanout": "2", "dpu-vblank": "1", "dpu-hz": "185", "backlight": "1", "vsync": "185",
            "hes-touch": "2", "hes-touch-wake": "1",
        })
        t3_args = replace_tokens(boot_args, {
            "dpu-scanout": "2", "dpu-vblank": "1", "dpu-hz": "185", "backlight": "1", "vsync": "185",
            "hes-touch": "3", "hes-touch-wake": "1",
        })
        t3_land_args = replace_tokens(boot_args, {
            "tb-land": "1", "dpu-scanout": "1", "dpu-vblank": "1", "dpu-hz": "185", "backlight": "1", "vsync": "185",
            "hes-touch": "3", "hes-touch-wake": "1",
        })
        notouch_args = replace_tokens(boot_args, {
            "dpu-scanout": "2", "dpu-vblank": "1", "dpu-hz": "185", "backlight": "1", "vsync": "185",
            "hes-touch": "0",
        })
        t3_240_args = replace_tokens(boot_args, {
            "dpu-scanout": "2", "dpu-vblank": "1", "dpu-hz": "240", "dpu-allow-240": "1", "backlight": "1", "vsync": "240",
            "hes-touch": "3", "hes-touch-wake": "1",
        })
        t3_s1_120_args = replace_tokens(boot_args, {
            "dpu-scanout": "1", "dpu-vblank": "1", "dpu-hz": "120", "backlight": "1", "vsync": "120",
            "hes-touch": "3", "hes-touch-wake": "1",
        })
        t3_s2_120_args = replace_tokens(boot_args, {
            "dpu-scanout": "2", "dpu-vblank": "1", "dpu-hz": "120", "backlight": "1", "vsync": "120",
            "hes-touch": "3", "hes-touch-wake": "1",
        })
        t3_s2_sync_args = replace_tokens(boot_args, {
            "dpu-scanout": "2", "dpu-flip-sync": "1", "dpu-vblank": "1", "dpu-hz": "120", "backlight": "1", "vsync": "120",
            "hes-touch": "3", "hes-touch-wake": "1",
        })
        t3_land_120_args = replace_tokens(boot_args, {
            "tb-land": "1", "dpu-scanout": "1", "dpu-vblank": "1", "dpu-hz": "120", "backlight": "1", "vsync": "120",
            "hes-touch": "3", "hes-touch-wake": "1",
        })
        t3_gop_args = replace_tokens(boot_args, {
            "dpu-scanout": "0", "dpu-vblank": "0", "dpu-hz": "0", "backlight": "0", "vsync": "120",
            "hes-touch": "3", "hes-touch-wake": "1",
        })
        power_entries = []
        for level, label in ((1, "TSENS + shadow fan"), (2, "Raw BATTMGR"), (3, "Verified battery")):
            power_args = replace_tokens(t3_args, {"hes-power": str(level)})
            power_entries.extend([
                "[[entry]]",
                f'id = "xnu-p{level}"',
                f'title = "Power L{level} {label} + Touch L3 + DPU 185Hz"',
                'type = "xnu"',
                'path = "Payloads/kernel.macho"',
                *initrd_line,
                f'args = "{power_args}"',
                "",
            ])
        stage4c2_entries = []
        for eid, label, overrides in (
            ("xnu-f1", "Fan L1 SPMI Read-Only Census + Passive FG", {"hes-fan": "1"}),
            ("xnu-f2", "Fan L2 Guarded Active PWM + FG Tach", {"hes-fan": "2"}),
            ("xnu-u1", "USB-C Host L1 Read-Only Census + CDC On", {"hes-usb-host": "1"}),
            ("xnu-u2", "USB-C Host L2 xHCI Init (CDC Off)", {"hes-usb-cdc": "0", "hes-usb-host": "2"}),
            ("xnu-u3", "USB-C Host L3 macOS xHCI Stack + UCSI (CDC Off)", {"hes-usb-cdc": "0", "hes-usb-host": "3"}),
            ("xnu-u3c", "USB-C Host L3 macOS xHCI Stack (Early CDC Handoff)", {"hes-usb-cdc": "1", "hes-usb-host": "3"}),
            ("xnu-p3o", "Power L3 OCV Battery Estimator + Touch L3", {"hes-power": "3", "hes-batt-ocv": "1"}),
            ("xnu-p3g", "Power L3 Honor OEM Read-Only Gauge GET + OCV Fallback", {"hes-power": "3", "hes-batt-ocv": "1", "hes-batt-oem": "1"}),
            ("xnu-s1", "Power Key Display Off/On (System Awake)", {"hes-pwr-sleep": "2", "hes-touch-wake": "0"}),
            ("xnu-a1", "Audio L1 Read-Only + Haptics L1 Probe", {"hes-audio-probe": "1", "hes-haptics": "1"}),
            ("xnu-a3", "Audio L1 Read-Only + Haptics L3 Stereo Trigger", {"hes-audio-probe": "1", "hes-haptics": "3"}),
            ("xnu-w1", "WCN7850 Wi-Fi L1 + BT L1 Read-Only Census", {"hes-wifi": "1", "hes-bt": "1"}),
            ("xnu-w3", "WCN7850 Wi-Fi L3 + BT L3 Staged FW Hooks", {"hes-wifi": "3", "hes-bt": "3"}),
            ("xnu-c1", "Camera L1 + Flash L1 Read-Only Census", {"hes-camera": "1", "hes-flash": "1"}),
            ("xnu-c3", "Camera L3 Stream-Prep State Machine", {"hes-camera": "3", "hes-flash": "1"}),
        ):
            ea = replace_tokens(t3_args, overrides)
            stage4c2_entries.extend([
                "[[entry]]",
                f'id = "{eid}"',
                f'title = "{label} + Touch L3 + DPU 185Hz"',
                'type = "xnu"',
                'path = "Payloads/kernel.macho"',
                *initrd_line,
                f'args = "{ea}"',
                "",
            ])
        for enabled, trial_id, title, make_args in (
            (args.fan_trial, "xnu-f3", "Fan One-Shot: 30 Percent for About 5s after 60s (CDC On)", fan_trial_args),
            (args.fan_full_trial, "xnu-f4", "Fan One-Shot: 100 Percent for About 3s after 60s (CDC On)", fan_full_trial_args),
            (args.fan_auto, "xnu-fauto", "Automatic Thermal Fan Candidate (CDC On, Host and Radios Off)", fan_automatic_args),
        ):
            if not enabled:
                continue
            trial_args = make_args(t3_args)
            stage4c2_entries.extend([
                "[[entry]]",
                f'id = "{trial_id}"',
                f'title = "{title}"',
                'type = "xnu"',
                'path = "Payloads/kernel.macho"',
                *initrd_line,
                f'args = "{trial_args}"',
                "",
            ])
        if args.daily_check:
            joint_args = daily_check_args(t3_args)
            stage4c2_entries.extend([
                "[[entry]]",
                'id = "xnu-daily-check"',
                'title = "Joint Check: USB Host + OCV + Display Off/On (Fan Read-Only)"',
                'type = "xnu"',
                'path = "Payloads/kernel.macho"',
                *initrd_line,
                f'args = "{joint_args}"',
                "",
            ])
        if args.usb3_check:
            usb3_args = usb3_check_args(t3_args)
            stage4c2_entries.extend([
                "[[entry]]",
                'id = "xnu-u4"',
                'title = "Honor USB3 Host Check + OCV + Display Off/On (Fan Off)"',
                'type = "xnu"',
                'path = "Payloads/kernel.macho"',
                *initrd_line,
                f'args = "{usb3_args}"',
                "",
            ])
        toml_text = "\n".join([
            "version = 1",
            "[boot]",
            f"timeout = {args.timeout}",
            f'default = "{args.default_entry}"',
            "[ui]",
            'title = "Honor WIN Tablet (HES-W00) macOS 27.3 Stage 4C.2 (Touch + Power)"',
            "[kits]",
            "autoload = false",
            "",
            "[[entry]]",
            'id = "xnu"',
            'title = "Boot macOS 27.3 Touch L1 Identify + DPU 185Hz + A840v2"',
            'type = "xnu"',
            'path = "Payloads/kernel.macho"',
            *initrd_line,
            f'args = "{t1_args}"',
            "",
            "[[entry]]",
            'id = "xnu-t2"',
            'title = "Boot macOS 27.3 Touch L2 Decode & Track + DPU 185Hz + A840v2"',
            'type = "xnu"',
            'path = "Payloads/kernel.macho"',
            *initrd_line,
            f'args = "{t2_args}"',
            "",
            "[[entry]]",
            'id = "xnu-t3"',
            'title = "Boot macOS 27.3 Touch L3 Full HID Portrait + DPU 185Hz + A840v2"',
            'type = "xnu"',
            'path = "Payloads/kernel.macho"',
            *initrd_line,
            f'args = "{t3_args}"',
            "",
            *power_entries,
            *stage4c2_entries,
            "[[entry]]",
            'id = "xnu-t3-land"',
            'title = "Boot macOS 27.3 Touch L3 Full HID Landscape 2304x1440 + DPU 185Hz + A840v2"',
            'type = "xnu"',
            'path = "Payloads/kernel.macho"',
            *initrd_line,
            f'args = "{t3_land_args}"',
            "",
            "[[entry]]",
            'id = "xnu-notouch"',
            'title = "Boot macOS 27.3 Stage 4B Touch-Off Fallback + DPU 185Hz"',
            'type = "xnu"',
            'path = "Payloads/kernel.macho"',
            *initrd_line,
            f'args = "{notouch_args}"',
            "",
            "[[entry]]",
            'id = "xnu-t3-240"',
            'title = "Boot macOS 27.3 Touch L3 + DPU 240Hz Opt-In Probe (Clock-Limited)"',
            'type = "xnu"',
            'path = "Payloads/kernel.macho"',
            *initrd_line,
            f'args = "{t3_240_args}"',
            "",
            "[[entry]]",
            'id = "xnu-t3-s1-120"',
            'title = "Boot macOS 27.3 Touch L3 + DPU 120Hz Private Scanout (Anti-Flicker)"',
            'type = "xnu"',
            'path = "Payloads/kernel.macho"',
            *initrd_line,
            f'args = "{t3_s1_120_args}"',
            "",
            "[[entry]]",
            'id = "xnu-t3-s2-120"',
            'title = "Boot macOS 27.3 Touch L3 + DPU 120Hz Direct Zero-Copy (A/B)"',
            'type = "xnu"',
            'path = "Payloads/kernel.macho"',
            *initrd_line,
            f'args = "{t3_s2_120_args}"',
            "",
            "[[entry]]",
            'id = "xnu-t3-s2-sync"',
            'title = "Boot macOS 27.3 Touch L3 + DPU 120Hz Direct Sync (Anti-Flicker)"',
            'type = "xnu"',
            'path = "Payloads/kernel.macho"',
            *initrd_line,
            f'args = "{t3_s2_sync_args}"',
            "",
            "[[entry]]",
            'id = "xnu-t3-land-120"',
            'title = "Boot macOS 27.3 Touch L3 Landscape 2304x1440 + DPU 120Hz"',
            'type = "xnu"',
            'path = "Payloads/kernel.macho"',
            *initrd_line,
            f'args = "{t3_land_120_args}"',
            "",
            "[[entry]]",
            'id = "xnu-t3-gop"',
            'title = "Boot macOS 27.3 Touch L3 + Stock 120Hz GOP + A840v2 (Bisect)"',
            'type = "xnu"',
            'path = "Payloads/kernel.macho"',
            *initrd_line,
            f'args = "{t3_gop_args}"',
            "",
            "[[entry]]",
            'id = "reset"',
            'title = "Restart Device"',
            'type = "action"',
            'action = "reset"',
            "",
            "[[entry]]",
            'id = "shutdown"',
            'title = "Power Off"',
            'type = "action"',
            'action = "shutdown"',
            "",
        ])
    elif args.stage4b:
        p240_args = replace_tokens(boot_args, {
            "dpu-scanout": "2", "dpu-vblank": "1", "dpu-hz": "240", "backlight": "1", "vsync": "240",
        })
        land_args = replace_tokens(boot_args, {
            "tb-land": "1", "dpu-scanout": "1", "dpu-vblank": "1", "dpu-hz": "240", "backlight": "1", "vsync": "240",
        })
        p120_args = replace_tokens(boot_args, {
            "dpu-scanout": "2", "dpu-vblank": "1", "dpu-hz": "120", "backlight": "1", "vsync": "120",
        })
        gop_args = replace_tokens(boot_args, {
            "dpu-scanout": "0", "dpu-vblank": "0", "dpu-hz": "0", "backlight": "0", "vsync": "120",
        })
        toml_text = "\n".join([
            "version = 1",
            "[boot]",
            f"timeout = {args.timeout}",
            f'default = "{args.default_entry}"',
            "[ui]",
            'title = "Honor WIN Tablet (HES-W00) macOS 27.3 Stage 4B (DPU 240Hz)"',
            "[kits]",
            "autoload = false",
            "",
            "[[entry]]",
            'id = "xnu"',
            'title = "Boot macOS 27.3 DPU 240Hz + Adreno 840v2 (Portrait Zero-Copy)"',
            'type = "xnu"',
            'path = "Payloads/kernel.macho"',
            *initrd_line,
            f'args = "{p240_args}"',
            "",
            "[[entry]]",
            'id = "xnu-land"',
            'title = "Boot macOS 27.3 Landscape 2304x1440 + DPU 240Hz + A840v2"',
            'type = "xnu"',
            'path = "Payloads/kernel.macho"',
            *initrd_line,
            f'args = "{land_args}"',
            "",
            "[[entry]]",
            'id = "xnu-120"',
            'title = "Boot macOS 27.3 DPU 120Hz Safe + Adreno 840v2"',
            'type = "xnu"',
            'path = "Payloads/kernel.macho"',
            *initrd_line,
            f'args = "{p120_args}"',
            "",
            "[[entry]]",
            'id = "xnu-gop"',
            'title = "Boot macOS 27.3 Stage 4A GOP Baseline Fallback"',
            'type = "xnu"',
            'path = "Payloads/kernel.macho"',
            *initrd_line,
            f'args = "{gop_args}"',
            "",
            "[[entry]]",
            'id = "reset"',
            'title = "Restart Device"',
            'type = "action"',
            'action = "reset"',
            "",
            "[[entry]]",
            'id = "shutdown"',
            'title = "Power Off"',
            'type = "action"',
            'action = "shutdown"',
            "",
        ])
    elif args.stage4a:
        soft_drop = {
            "baldur-a840=2",
            "gpu-metal=1",
            "fb-gpu=1",
            "fb-half=2",
            "tu-debug=sysmem",
            "tu-cb=0",
        }
        soft_tokens = [t for t in boot_args.split() if t not in soft_drop]
        soft_tokens += ["baldur-a840=0", "baldur-soft-gpu=2", "legacy-frame-info=0"]
        soft_args = " ".join(soft_tokens)
        toml_text = "\n".join([
            "version = 1",
            "[boot]",
            f"timeout = {args.timeout}",
            f'default = "{args.default_entry}"',
            "[ui]",
            'title = "Honor WIN Tablet (HES-W00) macOS 27.3 Stage 4A (A840v2)"',
            "[kits]",
            "autoload = false",
            "",
            "[[entry]]",
            'id = "xnu"',
            'title = "Boot macOS 27.3 Adreno 840v2 GPU (yixin)"',
            'type = "xnu"',
            'path = "Payloads/kernel.macho"',
            *initrd_line,
            f'args = "{boot_args}"',
            "",
            "[[entry]]",
            'id = "xnu-soft"',
            'title = "Boot macOS 27.3 SoftMetal Safe Fallback"',
            'type = "xnu"',
            'path = "Payloads/kernel.macho"',
            *initrd_line,
            f'args = "{soft_args}"',
            "",
            "[[entry]]",
            'id = "reset"',
            'title = "Restart Device"',
            'type = "action"',
            'action = "reset"',
            "",
            "[[entry]]",
            'id = "shutdown"',
            'title = "Power Off"',
            'type = "action"',
            'action = "shutdown"',
            "",
        ])
    else:
        toml_text = "\n".join([
            "version = 1",
            "[boot]",
            f"timeout = {args.timeout}",
            f'default = "{args.default_entry}"',
            "[ui]",
            'title = "Honor WIN Tablet (HES-W00) macOS 27.3 Stage 3B.2"',
            "[kits]",
            "autoload = false",
            "",
            "[[entry]]",
            'id = "xnu"',
            'title = "Boot macOS 27.3 Desktop (8-Core + GOP + yixin)"',
            'type = "xnu"',
            'path = "Payloads/kernel.macho"',
            *initrd_line,
            f'args = "{boot_args}"',
            "",
            "[[entry]]",
            'id = "xnu-init"',
            'title = "Initialize macOS 27.3 Data and Boot (First Install)"',
            'type = "xnu"',
            'path = "Payloads/kernel.macho"',
            *initrd_line,
            f'args = "{boot_args} data-reset=1"',
            "",
            "[[entry]]",
            'id = "xnu-console"',
            'title = "Boot macOS 27.3 (Early Console Diagnostics)"',
            'type = "xnu"',
            'path = "Payloads/kernel.macho"',
            *initrd_line,
            f'args = "{console_args}"',
            "",
            "[[entry]]",
            'id = "xnu-1cpu"',
            'title = "Boot macOS 27.3 (1-CPU Safe Fallback)"',
            'type = "xnu"',
            'path = "Payloads/kernel.macho"',
            *initrd_line,
            f'args = "{fallback_args}"',
            "",
            "[[entry]]",
            'id = "reset"',
            'title = "Restart Device"',
            'type = "action"',
            'action = "reset"',
            "",
            "[[entry]]",
            'id = "shutdown"',
            'title = "Power Off"',
            'type = "action"',
            'action = "shutdown"',
            "",
        ])
    checked_entries, max_entry_id, max_entry_len = validate_kernel_menu(toml_text)
    print(f"[*] Verified {checked_entries} menu entries <= 1023 B (max: {max_entry_id} = {max_entry_len} B)")

    fat_files = {
        "kernel.macho": kernel_in,
        "kernel.macho.adt": adt_path,
        **extra_files,
    }
    fat_path = work_dir / "hes-m4-kernel.fat32"
    build_fat32_image(fat_path, payload_mib, toml_text, fat_files)
    verify_fat_kernel_magic(fat_path, work_dir)
    payload_path = fat_path if args.raw_fat else pack_unxnfat1(fat_path, work_dir / "hes-m4-kernel.unxnfat1")
    out_efi = out_dir / args.out_name
    build_chain_p2_efi(fd_path, payload_path, out_efi, work_dir)
    manifest = {
        "mode": "kernel",
        "efi": out_efi.name,
        "efi_size": out_efi.stat().st_size,
        "efi_sha256": sha256_file(out_efi),
        "fd_sha256": sha256_file(fd_path),
        "fat_mib": payload_mib,
        "payload_size": payload_path.stat().st_size,
        "payload_sha256": sha256_file(payload_path),
        "kernel_raw_size": kernel_in.stat().st_size,
        "kernel_sha256": sha256_file(kernel_in),
        "adt_sha256": sha256_file(adt_path),
        "boot_args": boot_args,
    }
    (out_dir / "m4-kernel-manifest.json").write_text(json.dumps(manifest, indent=2) + "\n", encoding="utf-8")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
