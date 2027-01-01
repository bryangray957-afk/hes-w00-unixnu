"""Prepare DarwinBoot, initial UFS inventory, SEC and ExitBootServices."""

import os
from . import fragment
from prepare_sec112 import replace_once


def darwin(r, dst):
    # HES recovery uses one pinned original v1 module. Keep the v2 parser intact.
    import hashlib
    import shutil

    driver = dst / "DarwinBoot"
    shutil.copytree(r / "upstream/drivers/DarwinBoot/DarwinBootPkg/Driver", driver, dirs_exist_ok=True)
    bundle = (r / "private/d45-work/trust.bin").read_bytes()
    if (
        hashlib.sha256(bundle).hexdigest()
        != "af64c7edf08583b68dd562f5cd64a1139d1b116ce2c6258a6d7f07da43968b6a"
    ):
        raise SystemExit("Unexpected recovery bundle")
    source = driver / "DarwinBoot.c"
    text = source.read_text()
    guard = "  if (Size < 8) { return FALSE; }"
    start = text.index(guard, text.index("ValidTrustCaches ("))
    array = ",\n".join(",".join(str(b) for b in bundle[i : i + 24]) for i in range(0, len(bundle), 24))
    check = fragment("restore-bundle.inc") % array
    source.write_text(text[:start] + check + text[start:])

    # D45: report visible Block I/O handles before the kernel hand-off.
    inf = driver / "DarwinBoot.inf"
    inf.write_text(inf.read_text().replace("[LibraryClasses]", "[LibraryClasses]\n  DevicePathLib"))
    text = source.read_text()
    marker = '  DEBUG ((DEBUG_ERROR, "kernel   va'
    assert text.count(marker) == 1
    probe = (r / "hes/scripts/hes-storage-probe.inc").read_text()
    source.write_text(
        "#include <Uefi.h>\n#include <Library/DevicePathLib.h>\n" + text.replace(marker, probe + marker)
    )

    # Opt-in diagnostic only. Keep D45 RAM payload and storage inventory unchanged.
    if os.environ.get("HES_UFS_D46") == "1" or os.environ.get("HES_UFS_D47") == "1":
        mm = dst / "Library/MemoryMapLib/MemoryMapLib.c"
        anchor = '  {"CRYPTO0_CRYPTO"'
        data = mm.read_text()
        assert data.count(anchor) == 1
        mm.write_text(
            data.replace(
                anchor,
                '  {"HES_UFSHC", 0x01D84000, 0x00001000, AddDev, MMAP_IO, UNCACHEABLE, MmIO, NS_DEVICE},\n'
                + anchor,
            )
        )
        inf.write_text(inf.read_text().replace("[LibraryClasses]", "[LibraryClasses]\n  IoLib"))
        sample = (r / "hes/scripts/hes-ufs-d46.inc").read_text()
        if os.environ.get("HES_UFS_D47") == "1":
            from ufs_d47 import combined_probe

            sample = combined_probe()
        source.write_text(
            "#include <Library/IoLib.h>\n" + source.read_text().replace(marker, sample + marker)
        )
    return source, marker


def handoff(r, u, dst, source):
    driver = source.parent
    mm = dst / "Library/MemoryMapLib/MemoryMapLib.c"
    if os.environ.get("HES_D110") == "1":
        assert os.environ.get("HES_UFS_D47") == "1"
        assert '"SMMU",               0x15000000, 0x00200000' in mm.read_text()
        before = '  DEBUG ((DEBUG_ERROR, "\\nExiting boot services.'
        code = source.read_text()
        assert code.count(before) == 1
        source.write_text(code.replace(before, (r / "hes/scripts/hes-route-d110.inc").read_text() + before))

    if os.environ.get("HES_D111") == "1":
        assert os.environ.get("HES_D110") == "1"
        code = source.read_text()
        anchor = "STATIC\nEFI_STATUS\nAllocateWindow ("
        entry = "  Status = gBS->LocateProtocol (&gUniXNULoaderProtocolGuid, NULL, &Existing);"
        late = '  DEBUG ((DEBUG_ERROR, "D110 FW S'
        assert code.count(anchor) == code.count(entry) == code.count(late) == 1
        # Same read sequence as the late sample, with no console or delay at entry.
        body, sep, _ = (r / "hes/scripts/hes-route-d110.inc").read_text().partition(late)
        assert sep
        early = (
            """STATIC UINT32 mEarly[7];
STATIC VOID HesEarly (VOID)
"""
            + body
            + fragment("early-ufs.inc")
        )
        report = r"""  DEBUG ((DEBUG_ERROR, "D111 ENTRY S%u N%u SLOT %08x\n", mEarly[0], mEarly[1], mEarly[2]));
  DEBUG ((DEBUG_ERROR, "D111 CTRL %08x FAULT %08x\n", mEarly[3], mEarly[4]));
  DEBUG ((DEBUG_ERROR, "D111 SMR %08x S2CR %08x\n", mEarly[5], mEarly[6]));
"""
        source.write_text(
            code.replace(anchor, early + anchor)
            .replace(entry, "  HesEarly ();\n" + entry)
            .replace(late, report + late)
        )

    if os.environ.get("HES_D112") == "1":
        assert os.environ.get("HES_D111") == "1" and os.environ["HES_REV"] in ("112", "113")
        from prepare_sec112 import install

        install(r, u, dst, source)
        if os.environ["HES_REV"] == "113":
            from prepare_sec112 import preserve_ufs

            preserve_ufs(u, dst, source)

    if os.environ.get("HES_D115") == "1":
        assert os.environ.get("HES_D112") == "1" and os.environ["HES_REV"] == "113"
        anchor = "STATIC UINT32 mEarly"
        replace_once(source, anchor, (r / "hes/scripts/map115.inc").read_text() + anchor)
        anchor = "              Run, Pending, After, High, Low));"
        replace_once(source, anchor, anchor + "\n" + (r / "hes/scripts/report115.inc").read_text())

    if os.environ.get("HES_D116") == "1":
        assert os.environ.get("HES_D115") == "1"
        anchor = "STATIC UINT32 mEarly"
        fixed = os.environ.get("HES_D124") == "1"
        if fixed:
            assert os.environ.get("HES_D118") == "1"
        prefix124 = "#define HES_FIXED124 0xBD210000ULL\n" if fixed else ""
        if os.environ.get("HES_D126") == "1":
            assert not fixed and os.environ.get("HES_D118") == "1"
            prefix124 = "#define HES_RANGE_MIN 0xBD220000ULL\n"
        replace_once(source, anchor, prefix124 + (r / "hes/scripts/reserve116.inc").read_text() + anchor)
        anchor = "  UINT64                          ArgsAddress;"
        replace_once(source, anchor, anchor + fragment("reserve-variables.inc"))
        anchor = "      if (Result == 8) {\n        UINT64 End = D.PhysicalStart"
        # Print D115 before refreshing the map, then reserve from that snapshot.
        end = "                (UINT32)(End >> 32), (UINT32)End));\n      }"
        replace_once(source, end, end + "\n" + (r / "hes/scripts/report116.inc").read_text())
        anchor = '  DEBUG ((DEBUG_ERROR, "D110 FW S'
        replace_once(
            source,
            anchor,
            r"""  DEBUG ((DEBUG_ERROR, "D116 HOLD S%u BASE %08x SIZE 00010000\n", Check116, (UINT32)Held116));
"""
            + anchor,
        )
        anchor = "    Status = gBS->ExitBootServices (mImage, Key);"
        replace_once(source, anchor, fragment("handoff-flush.inc") + anchor)
        anchor = "Fail:\n  if (Root != NULL)"
        replace_once(
            source, anchor, "Fail:\n  if (Held116) { gBS->FreePages (Held116, 16); }\n  if (Root != NULL)"
        )

    if os.environ.get("HES_D117") == "1":
        assert os.environ.get("HES_D116") == "1"
        anchor = '  DEBUG ((DEBUG_ERROR, "D116 HOLD S'
        replace_once(source, anchor, fragment("handoff-args.inc") + anchor)

    if os.environ.get("HES_D118") == "1":
        assert os.environ.get("HES_D117") == "1"
        anchor = "  if (Check116 == 8 && Held116 != 0) {"
        replace_once(source, anchor, (r / "hes/scripts/mark118.inc").read_text() + anchor)

    if os.environ.get("HES_EXIT_RECORD") == "1":
        assert os.environ.get("HES_D118") == "1"
        anchor = "    Status = gBS->ExitBootServices (mImage, Key);\n    if (!EFI_ERROR (Status)) {"
        replace_once(
            source,
            "// Inventory only. Do not start controllers, issue I/O or modify media.",
            fragment("storage-variables.inc"),
        )
        replace_once(
            driver / "DarwinBoot.inf",
            "[Packages]",
            "[Packages]\n  MdeModulePkg/MdeModulePkg.dec\n  QcomPkg/QcomPkg.dec",
        )
        replace_once(
            driver / "DarwinBoot.inf",
            "[Guids]",
            "[Guids]\n  gEfiUfsRPMBGuid" + "".join(f"\n  gEfiUfsLU{i}Guid" for i in range(8)),
        )
        replace_once(driver / "DarwinBoot.inf", "[Protocols]", fragment("storage-protocols.inc"))
        scan_anchor = "  EFI_STATUS Scan = gBS->LocateHandleBuffer (ByProtocol, &gEfiBlockIoProtocolGuid"
        replace_once(
            source,
            scan_anchor,
            (r / "hes/scripts/block_identity.inc").read_text()
            + (r / "hes/scripts/ufs_opens.inc").read_text()
            + (r / "hes/scripts/ufs_paths.inc").read_text()
            + (r / "hes/scripts/loaded_images.inc").read_text()
            + scan_anchor,
        )
        replace_once(
            source,
            "      if (Handles[I] == Request->Volume) { continue; }",
            (r / "hes/scripts/block_volume.inc").read_text(),
        )
        inv_anchor = '  DEBUG ((DEBUG_ERROR, "D45 BLK'
        replace_once(source, inv_anchor, (r / "hes/scripts/block_count.inc").read_text() + inv_anchor)
        raw_anchor = "    // No boot service runs between this map and ExitBootServices, so the records and the tables describe the"
        replace_once(
            source,
            raw_anchor,
            (r / "hes/scripts/raw_queues.inc").read_text()
            + (r / "hes/scripts/runtime_overlap.inc").read_text()
            + raw_anchor,
        )
        replace_once(
            source,
            anchor,
            (r / "hes/scripts/exit_record.inc").read_text()
            + anchor
            + "\n"
            + (r / "hes/scripts/exit_commit.inc").read_text(),
        )


def wide_pool(r, dst, joint):
    if os.getenv("HES_UFS_WIDE") == "1":
        # Keep HES116_SIZE and the original exit record at their old offsets.
        # Allocate and revalidate the whole larger reservation or retry at 64 KiB.
        assert os.getenv("HES_QUIET_BOOT") == "1" and os.getenv("HES_D126") == "1"
        boot = dst / "DarwinBoot/DarwinBoot.c"
        t = boot.read_text()
        a = t.index("STATIC UINT64\nHesRange116 (")
        b = t.index("  return Pick;\n}", a)
        t = (
            t[:a]
            + "STATIC UINT64 mPoolSize = 0x80000ULL;\n"
            + t[a:b].replace("HES116_SIZE", "mPoolSize")
            + t[b:]
        )
        report = (r / "hes/scripts/report116.inc").read_text().strip()
        assert t.count(report) == 1 and t.count("gBS->FreePages (Held116, 16)") == 2
        report2 = report.replace("EfiReservedMemoryType, 16,", "EfiReservedMemoryType, mPoolSize >> 12,")
        t = t.replace(
            report,
            fragment("reserve-retry.inc")
            + report2
            + """
        if (Held116) break;
      }""",
        ).replace("gBS->FreePages (Held116, 16)", "gBS->FreePages (Held116, mPoolSize >> 12)")
        t = t.replace("I < 16384; ++I) {\n      Words118", "I < (mPoolSize >> 2); ++I) {\n      Words118")
        assert "I < (mPoolSize >> 2)" in t
        t = t.replace("DarwinFlush (Held116, HES116_SIZE);", "DarwinFlush (Held116, mPoolSize);")
        t = t.replace(
            " hestag118=2147483647 heshold117=2048", " hestag118=2147483647 heswide=1 heshold117=2048"
        )
        t = t.replace(
            '" hestag118=%u", Tag118);',
            '" hestag118=%u heswide=%u", Tag118, (UINT32)(mPoolSize == 0x80000ULL));',
        )
        assert "heswide=%u" in t and "EfiReservedMemoryType, mPoolSize >> 12," in t
        if joint and os.getenv("HES_DAILY") == "1":
            from hes_handoff import compact

            t = compact(t)
        boot.write_text(t)
