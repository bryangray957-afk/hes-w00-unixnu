"""Publish the shim payload and configure bounded LZMA decoding."""

import os
import shutil
from . import fragment


def publish(r, dst, payload_bytes):
    # This SEC does not preserve x0 in a HOB. Publish only the FAT copied by hes-shim.
    driver = r / "upstream/package/UniXNUPkg/Driver/UniXNURamDiskDxe"
    for f in driver.glob("*.inf"):
        (dst / f.name).write_bytes(f.read_bytes())
    f = driver / "UniXNURamDiskDxe.c"
    s = f.read_text()
    s = s[: s.index("// Mu-Silicium SEC")] + s[s.index("#define RAM_BLOCK_SIZE") :]
    s = s[: s.index("PublishInitrd (")] + fragment("publish-initrd.inc") + s[s.index("  mRamBase = (UINT8") :]
    s = (
        s[: s.index("  EFI_HOB_GUID_TYPE  *Hob;")]
        + """  PublishInitrd ();
  return EFI_SUCCESS;
}
"""
    )
    if os.getenv("HES_DAILY") == "1":
        assert s.count("UINT64 End = 0xAD600000;") == 1
        s = s.replace("UINT64 End = 0xAD600000;", f"UINT64 End = 0x{0xAB000000 + payload_bytes:08X};")
    (dst / f.name).write_text(s)


def decompress(r, dst, menu):
    # Decode the compact HES FAT with the same Mu LZMA implementation as the FD.
    lz = next((r / "upstream/out/feeds").glob("mu_basecore-*/MdeModulePkg/Library/LzmaCustomDecompressLib"))
    shutil.copytree(lz, dst / "HesLzma", dirs_exist_ok=True)
    inf = dst / "UniXNURamDiskDxe.inf"
    s = inf.read_text().replace(
        "[Sources]", "[Sources]\n  HesLzma/LzmaDecompress.c\n  HesLzma/Sdk/C/LzmaDec.c"
    )
    s = s.replace("[Packages]", "[Packages]\n  MdeModulePkg/MdeModulePkg.dec")
    inf.write_text(
        "\n".join(line for line in s.splitlines() if "gEfiDecompressProtocolGuid" not in line) + "\n"
    )
    c = dst / "UniXNURamDiskDxe.c"
    s = c.read_text().replace("UNXNFAT1", "HESLZMA1").replace("(1024 * 1024)", "(4 * 1024 * 1024)")
    s = s.replace("#include <Protocol/Decompress.h>", '#include "HesLzma/LzmaDecompressLibInternal.h"')
    s = s.replace("STATIC EFI_DECOMPRESS_PROTOCOL  *mDecompress;", "STATIC BOOLEAN mPacked;")
    s = s.replace("mDecompress != NULL", "mPacked").replace("Length < 8", "Length <= 13")
    s = s.replace("mDecompress->GetInfo (mDecompress, ", "LzmaUefiDecompressGetInfo (")
    s = s.replace("mDecompress->Decompress (mDecompress, ", "LzmaUefiDecompress (").replace(
        "mChunkCache, DestinationBytes, mScratch, ScratchBytes", "mChunkCache, mScratch"
    )
    s = s.replace(
        "DestinationBytes != Expected",
        "DestinationBytes != Expected || ReadUnaligned64 ((CONST UINT64 *)(mRamBase + Offset + 5)) != Expected",
    )
    s = (
        s[: s.index("    Status = gBS->LocateProtocol (&gEfiDecompress")]
        + """    mPacked = TRUE;
"""
        + s[s.index("    mChunkCache = AllocatePool") :]
    )
    assert "mDecompress" not in s and "4 * 1024 * 1024" in s
    if os.getenv("HES_COMPACT_MENU") == "1":
        assert menu and s.count("HESLZMA1") == 2
        # A distinct magic prevents a legacy loader from exposing filtered bytes.
        s = s.replace("HESLZMA1", "HESBCJA1")
        anchor = "#define RAM_BLOCK_SIZE"
        check = "  if ((Offset < PACKED_HEADER_SIZE"
        ready = "    mCachedChunk = Index;"
        assert all(s.count(k) == 1 for k in (anchor, check, ready))
        s = s.replace(anchor, (r / "hes/scripts/hes-bcj.h").read_text() + "\n" + anchor)
        s = s.replace(
            check,
            """  BOOLEAN Filtered = (Length & 0x80000000U) != 0;
  Length &= 0x7FFFFFFFU;
"""
            + check,
        )
        s = s.replace(
            ready,
            """    if (Filtered) {
      HesUndoArm64Bcj (mChunkCache, Expected);
    }
"""
            + ready,
        )
    c.write_text(s)
