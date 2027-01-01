"""Copy the board package and validate its physical memory map."""

import csv
import re
import os
from . import fragment


def install(r, u, dst, payload_bytes):
    src = r / "private/mu/Platforms/Xiaomi/myronPkg"
    mods = [
        "UniXNUPkg/Application/UniXNU/UniXNU.inf",
        "UniXNUPkg/Driver/UniXNUDxe/UniXNUDxe.inf",
        "hesPkg/DarwinBoot/DarwinBoot.inf",
        "hesPkg/UniXNURamDiskDxe.inf",
        "MdeModulePkg/Universal/Disk/DiskIoDxe/DiskIoDxe.inf",
    ]
    ram = [
        (int(a, 16), int(b, 16) + 1)
        for a, b in re.findall(
            r"^([a-f0-9]+)-([a-f0-9]+) : System RAM$", (r / "private/iomem.txt").read_text(), re.M
        )
    ]
    res = [
        (int(row["base"], 16), int(row["end_exclusive"], 16))
        for row in csv.DictReader((r / "hes/live-reservations.csv").open())
        if row["base"]
    ]
    for f in src.rglob("*"):
        if not f.is_file():
            continue
        out = dst / str(f.relative_to(src)).replace("myron", "hes")
        out.parent.mkdir(parents=True, exist_ok=True)
        s = f.read_text().replace("myron", "hes")
        if f.suffix == ".dsc":
            s = re.sub(r"!elseif .*?\!endif", "!endif", s, flags=re.S)
            for a, b in [
                ("Kailua", "Kaanapali"),
                ("Xiaomi", "HONOR"),
                ("Redmi K90 Pro Max", "WIN Pad"),
                ("25102RKBEC", "HES-W00"),
                ("d24ap", "HES_W00_VA"),
                ("|1200", "|1440"),
                ("|2608", "|2304"),
                ("0xA760D000", "0xAA60D000"),
                ("DRIVER      = 1", "DRIVER      = 0"),
            ]:
                s = s.replace(a, b)
            s = (
                s.split("[Components]")[0]
                + "  UniXNULib|UniXNUPkg/Library/UniXNULib/UniXNULib.inf\n  FdtLib|MdePkg/Library/BaseFdtLib/BaseFdtLib.inf\n[Components]\n"
                + "\n".join("  " + m for m in mods)
                + "\n"
            )
        if f.suffix == ".fdf":
            s = (
                "\n".join(
                    l
                    for l in s.splitlines()
                    if not any(x in l for x in ["Acpi", "ACPI", "IortDt", "RamManager", "Extra.fdf"])
                )
                + "\n"
            )
            s = s.replace("!include Include/RAW.inc", "\n  ".join("INF " + m for m in mods))
        if f.suffix == ".inc":
            s = "\n".join(l for l in s.splitlines() if "aston" not in l and "Binaries/" not in l) + "\n"
            if f.name == "RAW.inc":
                s = ""
        if f.name == "MemoryMapLib.c":
            layout = s[s.index('  {"FD_Reserved"') : s.index('  {"Kernel"')].replace("0xA7", "0xAA")
            if os.getenv("HES_DAILY") == "1":
                from hes_memory import firmware, verify

                verify()
                layout += firmware(payload_bytes)
            else:
                layout += """  {"HES_Payload", 0xAB000000, 0x02600000, AddMem, SYS_MEM, SYS_MEM_CAP, Reserv, WRITE_BACK_XN},
  {"DXE_Heap", 0xB8000000, 0x0BDD0000, AddMem, SYS_MEM, SYS_MEM_CAP, Conv, WRITE_BACK_XN},
  {"XNU_RAM", 0x8C0000000, 0x325800000, AddMem, SYS_MEM, SYS_MEM_CAP, Conv, WRITE_BACK_XN},
"""
            last = 0
            for a, n in re.findall(r"0x([0-9A-F]+), 0x([0-9A-F]+)", layout):
                a = int(a, 16)
                b = a + int(n, 16)
                assert (
                    last <= a
                    and any(x <= a < b <= y for x, y in ram)
                    and not any(x < b and y > a for x, y in res)
                ), hex(a)
                last = b
            s = (
                s[: s.index("  // Stock reserved")]
                + layout
                + """  {"Display_Reserved", 0xFC800000, 0x02B00000, AddMem, MEM_RES, SYS_MEM_CAP, Reserv, WRITE_BACK_XN},
"""
                + s[s.index("  // Other Memory") :]
            )
        out.write_text(s)
    (u / "Resources/Configs/hes.toml").write_text(fragment("board.toml"))
