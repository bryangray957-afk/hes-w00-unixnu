#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Offline LUN 0 GPT expansion (64 -> 128 entries) builder and auditor for HES-W00.

This tool operates strictly on offline binary files. It NEVER writes to any block
device or USB endpoint.

Geometry (live-verified by Stage 3B.1 Attempt #7 + extracted/0_gpt_main0.img):
  - Sector size:         4096 bytes
  - Total sectors:       124637184 (last LBA 124637183)
  - Usable range:        6 .. 124636671
  - Primary entries LBA: 2 .. 3 (64x128) -> 2 .. 5 (128x128, reusing free LBA 4..5)
  - Backup entries LBA:  124636672 .. 124636673 -> 124636672 .. 124636675
  - sda1..sda62:         byte-for-byte untouched
  - sda63 userdata:      4573184 .. 124619263 (457.94 GiB) -> 4573184 .. 83216383 (300.00 GiB)
  - sda64 efisp:         124619264 .. 124636671 (68 MiB, byte-for-byte untouched)
  - sda65 unixnu:        83216384 .. 124619263 (157.94 GiB, 1 MiB aligned)
"""
from __future__ import annotations

import argparse
import hashlib
import json
import struct
import uuid
import zlib
from pathlib import Path

SECTOR_SIZE = 4096
LUN0_TOTAL_SECTORS = 124637184
LUN0_LAST_LBA = 124637183
FIRST_USABLE = 6
LAST_USABLE = 124636671
PRIM_ENT_LBA = 2
BKP_ENT_LBA = 124636672
OLD_NUM_ENTRIES = 64
NEW_NUM_ENTRIES = 128
ENTRY_SIZE = 128
NEW_ENTRY_SECTORS = (NEW_NUM_ENTRIES * ENTRY_SIZE + SECTOR_SIZE - 1) // SECTOR_SIZE  # 4
GPT_HDR_SIZE = 92

EXPECTED_ORIG_HDR_CRC = 0xBCAD7EE8
EXPECTED_ORIG_ENT_CRC = 0xE97D4297

USERDATA_IDX = 62  # sda63
EFISP_IDX = 63     # sda64
UNIXNU_IDX = 64    # sda65

USERDATA_FIRST = 4573184
USERDATA_ORIG_LAST = 124619263
USERDATA_NEW_LAST = 83216383   # 78,643,200 sectors = 300.000 GiB
UNIXNU_FIRST = 83216384        # 1 MiB aligned (83216384 % 256 == 0)
UNIXNU_LAST = 124619263        # 41,402,880 sectors = 157.939 GiB
EFISP_FIRST = 124619264
EFISP_LAST = 124636671

LINUX_DATA_TYPE_GUID = uuid.UUID("0FC63DAF-8483-4772-8E79-3D69D8477DE4").bytes_le


def sha256_bytes(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()


def gpt_crc32(data: bytes, *, header: bool = False) -> int:
    buf = data[:16] + b"\x00\x00\x00\x00" + data[20:] if header else data
    return zlib.crc32(buf) & 0xFFFFFFFF


def entry_name(entry: bytes) -> str:
    return entry[56:128].decode("utf-16le").rstrip("\x00")


def entry_used(entry: bytes) -> bool:
    return any(entry[:16])


def self_audit(
    orig_main_img: bytes,
    prim_lba1_to_5: bytes,
    bkp_entries: bytes,
    bkp_hdr: bytes,
) -> dict:
    """Verify every invariant enforced by BaldurDataWindow.h (baldurVerifyStoreIdentity)."""
    if len(prim_lba1_to_5) != 5 * SECTOR_SIZE:
        raise ValueError(f"prim_lba1_to_5 must be {5 * SECTOR_SIZE} bytes, got {len(prim_lba1_to_5)}")
    if len(bkp_entries) != NEW_ENTRY_SECTORS * SECTOR_SIZE:
        raise ValueError(f"bkp_entries must be {NEW_ENTRY_SECTORS * SECTOR_SIZE} bytes, got {len(bkp_entries)}")
    if len(bkp_hdr) != SECTOR_SIZE:
        raise ValueError(f"bkp_hdr must be {SECTOR_SIZE} bytes, got {len(bkp_hdr)}")

    ph = prim_lba1_to_5[:SECTOR_SIZE]
    pent = prim_lba1_to_5[SECTOR_SIZE:]

    # 1. Signatures, revision, header size, reserved
    for label, hdr in (("primary", ph), ("backup", bkp_hdr)):
        if hdr[:8] != b"EFI PART":
            raise ValueError(f"{label} GPT signature mismatch")
        if struct.unpack_from("<III", hdr, 8) != (0x00010000, GPT_HDR_SIZE, 0):
            # bytes 8..11 rev, 12..15 hdr_sz, 20..23 reserved checked below
            rev, hsz = struct.unpack_from("<II", hdr, 8)
            rsv = struct.unpack_from("<I", hdr, 20)[0]
            if (rev, hsz, rsv) != (0x00010000, GPT_HDR_SIZE, 0):
                raise ValueError(f"{label} GPT rev/hdr_size/reserved invalid")
        stored_crc = struct.unpack_from("<I", hdr, 16)[0]
        calc_crc = gpt_crc32(hdr[:GPT_HDR_SIZE], header=True)
        if stored_crc != calc_crc:
            raise ValueError(f"{label} GPT header CRC mismatch: {stored_crc:#x} != {calc_crc:#x}")

    # 2. Primary / backup LBA links and geometry
    p_my, p_alt, p_fu, p_lu = struct.unpack_from("<4Q", ph, 24)
    b_my, b_alt, b_fu, b_lu = struct.unpack_from("<4Q", bkp_hdr, 24)
    p_elba, p_num, p_esz, p_ecrc = struct.unpack_from("<QIII", ph, 72)
    b_elba, b_num, b_esz, b_ecrc = struct.unpack_from("<QIII", bkp_hdr, 72)

    if (p_my, p_alt, p_fu, p_lu) != (1, LUN0_LAST_LBA, FIRST_USABLE, LAST_USABLE):
        raise ValueError(f"primary LBA fields unexpected: {(p_my, p_alt, p_fu, p_lu)}")
    if (b_my, b_alt, b_fu, b_lu) != (LUN0_LAST_LBA, 1, FIRST_USABLE, LAST_USABLE):
        raise ValueError(f"backup LBA fields unexpected: {(b_my, b_alt, b_fu, b_lu)}")
    if ph[56:72] != bkp_hdr[56:72]:
        raise ValueError("primary/backup disk GUID mismatch")
    if (p_elba, p_num, p_esz) != (PRIM_ENT_LBA, NEW_NUM_ENTRIES, ENTRY_SIZE):
        raise ValueError(f"primary entry geometry unexpected: {(p_elba, p_num, p_esz)}")
    if (b_elba, b_num, b_esz) != (BKP_ENT_LBA, NEW_NUM_ENTRIES, ENTRY_SIZE):
        raise ValueError(f"backup entry geometry unexpected: {(b_elba, b_num, b_esz)}")
    if p_fu < p_elba + NEW_ENTRY_SECTORS:
        raise ValueError("first_usable overlaps primary entry array")
    if b_elba <= p_lu or b_elba + NEW_ENTRY_SECTORS > b_my:
        raise ValueError("backup entry array overlaps usable range or backup header")

    # 3. Entries CRC and primary/backup byte equality
    if pent != bkp_entries:
        raise ValueError("primary and backup entry arrays differ")
    calc_ecrc = gpt_crc32(pent, header=False)
    if p_ecrc != calc_ecrc or b_ecrc != calc_ecrc:
        raise ValueError(f"entries CRC mismatch: p={p_ecrc:#x} b={b_ecrc:#x} calc={calc_ecrc:#x}")

    # 4. Compare original entries (byte-for-byte preservation checks)
    orig_entries = orig_main_img[PRIM_ENT_LBA * SECTOR_SIZE : (PRIM_ENT_LBA + 2) * SECTOR_SIZE]
    for i in range(USERDATA_IDX):
        if pent[i * ENTRY_SIZE : (i + 1) * ENTRY_SIZE] != orig_entries[i * ENTRY_SIZE : (i + 1) * ENTRY_SIZE]:
            raise ValueError(f"sda{i + 1} modified! Refusing.")
    if pent[EFISP_IDX * ENTRY_SIZE : (EFISP_IDX + 1) * ENTRY_SIZE] != orig_entries[EFISP_IDX * ENTRY_SIZE : (EFISP_IDX + 1) * ENTRY_SIZE]:
        raise ValueError("sda64 efisp modified! Refusing.")

    # 5. Check userdata (preserved start, type, unique GUID, flags, name; shrunk to 300 GiB)
    orig_ud = orig_entries[USERDATA_IDX * ENTRY_SIZE : (USERDATA_IDX + 1) * ENTRY_SIZE]
    new_ud = pent[USERDATA_IDX * ENTRY_SIZE : (USERDATA_IDX + 1) * ENTRY_SIZE]
    if new_ud[:40] != orig_ud[:40] or new_ud[48:] != orig_ud[48:]:
        raise ValueError("sda63 userdata metadata changed outside last_lba")
    ud_fl, ud_ll = struct.unpack_from("<QQ", new_ud, 32)
    if (ud_fl, ud_ll) != (USERDATA_FIRST, USERDATA_NEW_LAST):
        raise ValueError(f"sda63 userdata range unexpected: {ud_fl}..{ud_ll}")
    ud_gib = (ud_ll - ud_fl + 1) * SECTOR_SIZE / (1024 ** 3)
    if abs(ud_gib - 300.0) > 1e-9:
        raise ValueError(f"sda63 userdata not 300.000 GiB: {ud_gib}")

    # 6. Check unixnu (sda65)
    ux = pent[UNIXNU_IDX * ENTRY_SIZE : (UNIXNU_IDX + 1) * ENTRY_SIZE]
    if not entry_used(ux) or ux[:16] != LINUX_DATA_TYPE_GUID or not any(ux[16:32]):
        raise ValueError("sda65 unixnu type/unique GUID invalid")
    if entry_name(ux) != "unixnu":
        raise ValueError(f"sda65 name unexpected: {entry_name(ux)!r}")
    ux_fl, ux_ll = struct.unpack_from("<QQ", ux, 32)
    if (ux_fl, ux_ll) != (UNIXNU_FIRST, UNIXNU_LAST):
        raise ValueError(f"sda65 unixnu range unexpected: {ux_fl}..{ux_ll}")
    if (ux_fl * SECTOR_SIZE) % (1024 * 1024) != 0:
        raise ValueError("sda65 unixnu start not 1 MiB aligned")
    ux_gib = (ux_ll - ux_fl + 1) * SECTOR_SIZE / (1024 ** 3)

    # 7. Check all 65 used partitions have valid bounds and zero overlaps
    spans = []
    used_count = 0
    for i in range(NEW_NUM_ENTRIES):
        ent = pent[i * ENTRY_SIZE : (i + 1) * ENTRY_SIZE]
        if not entry_used(ent):
            continue
        used_count += 1
        fl, ll = struct.unpack_from("<QQ", ent, 32)
        if fl < FIRST_USABLE or ll < fl or ll > LAST_USABLE:
            raise ValueError(f"sda{i + 1} bounds out of usable range: {fl}..{ll}")
        for prev_i, prev_fl, prev_ll in spans:
            if fl <= prev_ll and prev_fl <= ll:
                raise ValueError(f"sda{i + 1} ({fl}..{ll}) overlaps sda{prev_i + 1} ({prev_fl}..{prev_ll})")
        spans.append((i, fl, ll))
    if used_count != 65:
        raise ValueError(f"expected 65 used entries, got {used_count}")

    return {
        "primary_hdr_crc": f"0x{struct.unpack_from('<I', ph, 16)[0]:08x}",
        "backup_hdr_crc": f"0x{struct.unpack_from('<I', bkp_hdr, 16)[0]:08x}",
        "entries_crc": f"0x{p_ecrc:08x}",
        "num_entries": NEW_NUM_ENTRIES,
        "used_entries": used_count,
        "userdata_lba": [ud_fl, ud_ll],
        "userdata_gib": round(ud_gib, 3),
        "unixnu_lba": [ux_fl, ux_ll],
        "unixnu_bytes": (ux_ll - ux_fl + 1) * SECTOR_SIZE,
        "unixnu_gib": round(ux_gib, 3),
        "unixnu_unique_guid": str(uuid.UUID(bytes_le=ux[16:32])),
        "efisp_lba": [EFISP_FIRST, EFISP_LAST],
    }


def build_offline(orig_main_path: Path, orig_bkp_path: Path, out_dir: Path) -> None:
    orig_main = orig_main_path.read_bytes()
    orig_bkp = orig_bkp_path.read_bytes()
    if len(orig_main) < 4 * SECTOR_SIZE or len(orig_bkp) < 3 * SECTOR_SIZE:
        raise SystemExit("ERROR: original GPT backup images are too small")

    ph_orig = orig_main[SECTOR_SIZE : 2 * SECTOR_SIZE]
    ent_orig = orig_main[PRIM_ENT_LBA * SECTOR_SIZE : (PRIM_ENT_LBA + 2) * SECTOR_SIZE]
    bh_orig = orig_bkp[-SECTOR_SIZE:]

    if ph_orig[:8] != b"EFI PART" or bh_orig[:8] != b"EFI PART":
        raise SystemExit("ERROR: original GPT signature missing")
    orig_hdr_crc = struct.unpack_from("<I", ph_orig, 16)[0]
    orig_ent_crc = struct.unpack_from("<I", ph_orig, 88)[0]
    if orig_hdr_crc != EXPECTED_ORIG_HDR_CRC or orig_ent_crc != EXPECTED_ORIG_ENT_CRC:
        raise SystemExit(
            f"ERROR: original GPT CRC mismatch: hdr={orig_hdr_crc:#x} ent={orig_ent_crc:#x} "
            f"(expected {EXPECTED_ORIG_HDR_CRC:#x}/{EXPECTED_ORIG_ENT_CRC:#x})"
        )
    if struct.unpack_from("<QII", ph_orig, 72) != (PRIM_ENT_LBA, OLD_NUM_ENTRIES, ENTRY_SIZE):
        raise SystemExit("ERROR: original primary entry geometry mismatch")
    if entry_name(ent_orig[USERDATA_IDX * ENTRY_SIZE : (USERDATA_IDX + 1) * ENTRY_SIZE]) != "userdata":
        raise SystemExit("ERROR: sda63 is not userdata")
    if entry_name(ent_orig[EFISP_IDX * ENTRY_SIZE : (EFISP_IDX + 1) * ENTRY_SIZE]) != "efisp":
        raise SystemExit("ERROR: sda64 is not efisp")
    if struct.unpack_from("<QQ", ent_orig, USERDATA_IDX * ENTRY_SIZE + 32) != (USERDATA_FIRST, USERDATA_ORIG_LAST):
        raise SystemExit("ERROR: sda63 original bounds mismatch")
    if struct.unpack_from("<QQ", ent_orig, EFISP_IDX * ENTRY_SIZE + 32) != (EFISP_FIRST, EFISP_LAST):
        raise SystemExit("ERROR: sda64 original bounds mismatch")

    # Build expanded 128-entry table (zero-filled slots 64..127 initially)
    new_entries = bytearray(NEW_NUM_ENTRIES * ENTRY_SIZE)
    new_entries[: len(ent_orig)] = ent_orig

    # Shrink sda63 userdata last_lba only
    struct.pack_into("<Q", new_entries, USERDATA_IDX * ENTRY_SIZE + 40, USERDATA_NEW_LAST)

    # Create sda65 unixnu
    ux_ent = bytearray(ENTRY_SIZE)
    ux_ent[0:16] = LINUX_DATA_TYPE_GUID
    ux_ent[16:32] = uuid.uuid4().bytes_le
    struct.pack_into("<QQQ", ux_ent, 32, UNIXNU_FIRST, UNIXNU_LAST, 0)
    ux_name = "unixnu".encode("utf-16le")
    ux_ent[56 : 56 + len(ux_name)] = ux_name
    new_entries[UNIXNU_IDX * ENTRY_SIZE : (UNIXNU_IDX + 1) * ENTRY_SIZE] = ux_ent

    new_ent_bytes = bytes(new_entries)
    new_ent_crc = gpt_crc32(new_ent_bytes, header=False)

    new_ph = bytearray(ph_orig)
    struct.pack_into("<I", new_ph, 80, NEW_NUM_ENTRIES)
    struct.pack_into("<I", new_ph, 88, new_ent_crc)
    struct.pack_into("<I", new_ph, 16, 0)
    struct.pack_into("<I", new_ph, 16, gpt_crc32(bytes(new_ph[:GPT_HDR_SIZE]), header=True))

    new_bh = bytearray(bh_orig)
    struct.pack_into("<I", new_bh, 80, NEW_NUM_ENTRIES)
    struct.pack_into("<I", new_bh, 88, new_ent_crc)
    struct.pack_into("<I", new_bh, 16, 0)
    struct.pack_into("<I", new_bh, 16, gpt_crc32(bytes(new_bh[:GPT_HDR_SIZE]), header=True))

    prim_lba1_to_5 = bytes(new_ph) + new_ent_bytes
    audit = self_audit(orig_main, prim_lba1_to_5, new_ent_bytes, bytes(new_bh))

    out_dir.mkdir(parents=True, exist_ok=True)
    p_prim = out_dir / "gpt_primary_lba1_to_5.bin"
    p_bent = out_dir / "gpt_backup_entries_lba124636672_to_124636675.bin"
    p_bhdr = out_dir / "gpt_backup_hdr_lba124637183.bin"
    p_prim.write_bytes(prim_lba1_to_5)
    p_bent.write_bytes(new_ent_bytes)
    p_bhdr.write_bytes(bytes(new_bh))

    plan = {
        "device": "HES-W00",
        "lun": 0,
        "sector_size": SECTOR_SIZE,
        "orig_primary_hdr_crc": f"0x{orig_hdr_crc:08x}",
        "orig_entries_crc": f"0x{orig_ent_crc:08x}",
        "audit": audit,
        "artifacts": {
            p_prim.name: {"lba_start": 1, "sectors": 5, "bytes": len(prim_lba1_to_5), "sha256": sha256_bytes(prim_lba1_to_5)},
            p_bent.name: {"lba_start": BKP_ENT_LBA, "sectors": 4, "bytes": len(new_ent_bytes), "sha256": sha256_bytes(new_ent_bytes)},
            p_bhdr.name: {"lba_start": LUN0_LAST_LBA, "sectors": 1, "bytes": len(new_bh), "sha256": sha256_bytes(bytes(new_bh))},
        },
        "hardware_written": False,
    }
    plan_path = out_dir / "gpt_plan.json"
    plan_path.write_text(json.dumps(plan, indent=2) + "\n", encoding="utf-8")
    print("SELF_AUDIT_OK")
    print(json.dumps(plan, indent=2))


def verify_artifacts(orig_main_path: Path, out_dir: Path) -> None:
    plan = json.loads((out_dir / "gpt_plan.json").read_text(encoding="utf-8"))
    orig_main = orig_main_path.read_bytes()
    p_prim = (out_dir / "gpt_primary_lba1_to_5.bin").read_bytes()
    p_bent = (out_dir / "gpt_backup_entries_lba124636672_to_124636675.bin").read_bytes()
    p_bhdr = (out_dir / "gpt_backup_hdr_lba124637183.bin").read_bytes()
    for name, data in (
        ("gpt_primary_lba1_to_5.bin", p_prim),
        ("gpt_backup_entries_lba124636672_to_124636675.bin", p_bent),
        ("gpt_backup_hdr_lba124637183.bin", p_bhdr),
    ):
        expected = plan["artifacts"][name]["sha256"]
        actual = sha256_bytes(data)
        if actual != expected:
            raise SystemExit(f"ERROR: SHA-256 mismatch on {name}: {actual} != {expected}")
    audit = self_audit(orig_main, p_prim, p_bent, p_bhdr)
    print("VERIFY_ARTIFACTS_OK")
    print(json.dumps(audit, indent=2))


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    sub = ap.add_subparsers(dest="cmd", required=True)

    b = sub.add_parser("build-offline", help="Generate offline 128-entry GPT blobs and audit them")
    b.add_argument("orig_main_img", type=Path)
    b.add_argument("orig_backup_img", type=Path)
    b.add_argument("--out-dir", type=Path, required=True)

    v = sub.add_parser("verify-artifacts", help="Re-verify generated GPT blobs against original backup")
    v.add_argument("orig_main_img", type=Path)
    v.add_argument("--dir", type=Path, required=True)

    args = ap.parse_args()
    if args.cmd == "build-offline":
        build_offline(args.orig_main_img.resolve(), args.orig_backup_img.resolve(), args.out_dir.resolve())
    else:
        verify_artifacts(args.orig_main_img.resolve(), args.dir.resolve())
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
