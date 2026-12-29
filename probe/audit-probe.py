#!/usr/bin/env python3
"""Static safety & ABI auditor for Stage 1 ARM64 UEFI probes."""

from __future__ import annotations

import hashlib
import pathlib
import struct
import sys

OUT_DIR = pathlib.Path(__file__).resolve().parent / "out"
DEFAULT_TARGETS = (
    OUT_DIR / "hes-ping-ret.efi",
    OUT_DIR / "hes-ping-exit.efi",
    OUT_DIR / "hes-probe.efi",
)

# Storage / write protocol GUIDs that MUST NOT exist in a Stage 1 read-only probe
FORBIDDEN_GUIDS = {
    "EFI_BLOCK_IO_PROTOCOL": bytes.fromhex("215b4e965964d2118e3900a0c969723b"),
    "EFI_BLOCK_IO2_PROTOCOL": bytes.fromhex("2ae177a782035a4b85e16be24a627556"),
    "EFI_SIMPLE_FILE_SYSTEM_PROTOCOL": bytes.fromhex("225b4e965964d2118e3900a0c969723b"),
    "EFI_SCSI_PASS_THRU_PROTOCOL": bytes.fromhex("c5f7b4a5e19fd2118e3f00a0c969723b"),
    "EFI_EXT_SCSI_PASS_THRU_PROTOCOL": bytes.fromhex("8f123b142c15d511b20800a0c969723b"),
    "EFI_UFS_DEVICE_CONFIG_PROTOCOL": bytes.fromhex("8b5a1ab8d4651946ab95e3a4282e9f1b"),
}

FORBIDDEN_STRINGS = (
    b"UFSDxe",
    b"SdccDxe",
    b"WriteBlocks",
    b"EraseBlocks",
    b"SetVariable",
    b"ExitBootServices",
    b"ResetSystem",
    b"__chkstk",
)


def audit_one(efi_path: pathlib.Path) -> int:
    print(f"=== Auditing {efi_path} ===")
    if not efi_path.is_file():
        print(f"FAIL: missing {efi_path}")
        return 1

    data = efi_path.read_bytes()
    sha256 = hashlib.sha256(data).hexdigest()
    errors: list[str] = []

    if len(data) < 0x100 or data[:2] != b"MZ":
        errors.append("Missing MZ DOS header")
    else:
        pe_off = struct.unpack_from("<I", data, 0x3C)[0]
        if pe_off + 24 > len(data) or data[pe_off : pe_off + 4] != b"PE\x00\x00":
            errors.append("Missing PE\\0\\0 signature")
        else:
            machine, num_sec, _ts, _ps, _ns, opt_sz, _chars = struct.unpack_from(
                "<HHIIIHH", data, pe_off + 4
            )
            opt_off = pe_off + 24
            magic = struct.unpack_from("<H", data, opt_off)[0]
            if machine != 0xAA64:
                errors.append(f"Expected ARM64 machine 0xaa64, got {hex(machine)}")
            if magic != 0x020B:
                errors.append(f"Expected PE32+ magic 0x020b, got {hex(magic)}")
            entry_rva = struct.unpack_from("<I", data, opt_off + 16)[0]
            subsystem = struct.unpack_from("<H", data, opt_off + 68)[0]
            num_dirs = struct.unpack_from("<I", data, opt_off + 108)[0]
            import_rva, import_sz = (0, 0)
            reloc_rva, reloc_sz = (0, 0)
            if num_dirs >= 2 and opt_sz >= 128:
                import_rva, import_sz = struct.unpack_from("<II", data, opt_off + 112 + 8)
            if num_dirs >= 6 and opt_sz >= 160:
                reloc_rva, reloc_sz = struct.unpack_from("<II", data, opt_off + 112 + 5 * 8)
            if entry_rva == 0:
                errors.append("EntryPoint RVA is 0")
            if subsystem != 10:
                errors.append(f"Expected EFI_APPLICATION subsystem 10, got {subsystem}")
            if import_sz != 0 or import_rva != 0:
                errors.append(f"Unexpected PE import directory: rva={hex(import_rva)} size={import_sz}")
            if reloc_sz != 0 or reloc_rva != 0:
                errors.append(
                    f"Unexpected PE base relocation directory: rva={hex(reloc_rva)} size={reloc_sz}"
                )

            print(
                f"PE OK: machine={hex(machine)} magic={hex(magic)} sections={num_sec} "
                f"entry_rva={hex(entry_rva)} subsystem={subsystem} imports=0 relocs=0"
            )

    for name, guid_bytes in FORBIDDEN_GUIDS.items():
        if guid_bytes in data:
            errors.append(f"Forbidden protocol GUID present: {name}")

    for s in FORBIDDEN_STRINGS:
        if s in data:
            errors.append(f"Forbidden symbol/string present: {s.decode('ascii', 'ignore')}")

    print(f"Size: {len(data):,} bytes")
    print(f"SHA256: {sha256}")

    if errors:
        print("AUDIT FAILED:")
        for e in errors:
            print(f"  - {e}")
        return 1

    print(
        "AUDIT PASSED: valid freestanding ARM64 EFI_APPLICATION, zero imports, "
        "zero relocations, zero storage/write protocols."
    )
    return 0


def main(argv: list[str]) -> int:
    if len(argv) == 1:
        targets = [OUT_DIR / "hes-probe.efi"]
    elif len(argv) == 2 and argv[1] == "--all":
        targets = list(DEFAULT_TARGETS)
    else:
        targets = [pathlib.Path(a) for a in argv[1:]]

    rc = 0
    for target in targets:
        if audit_one(target) != 0:
            rc = 1
    return rc


if __name__ == "__main__":
    sys.exit(main(sys.argv))
