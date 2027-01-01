"""Select the console, quiet startup or interactive boot menu."""

import os
import shutil
from . import fragment
from prepare_sec112 import replace_once


def install(u, dst, quiet, menu):
    # HES diagnostic console: start an assertion on a fresh line away from rounded corners.
    lib = "FrameBufferSerialPortLib"
    shutil.copytree(u / "Silicon/Silicium/SiliciumPkg/Library" / lib, dst / lib, dirs_exist_ok=True)
    c = dst / lib / (lib + ".c")
    s = c.read_text()
    marker = "  // Write Debug Message to Frame Buffer"
    assert marker in s
    s = s.replace(marker, fragment("framebuffer.inc") + marker)
    for revision in range(108, 47, -1):
        if os.environ.get(f"HES_D{revision}") == "1":
            s = s.replace("HES-W00 D45", f"HES-W00 D{revision}")
            break
    if quiet and not menu:
        assert os.getenv("HES_DESKTOP") == "1"
        pos = s.index("{", s.index("SerialPortWrite (")) + 1
        s = s[:pos] + "\n  return NumberOfBytes; // HES quiet framebuffer console\n" + s[pos:]
    c.write_text(s)
    dsc = dst / "hes.dsc"
    dsc.write_text(
        dsc.read_text().replace(
            "[LibraryClasses]",
            "[LibraryClasses]\n  SerialPortLib|hesPkg/FrameBufferSerialPortLib/FrameBufferSerialPortLib.inf",
        )
    )
    # No interactive FormBrowser2 in this diagnostic FD. Use BmDriverHealth's
    # documented ZeroGuid configuration, leaving all debug assertions enabled.
    section = "[PcdsFixedAtBuild]"
    content = dsc.read_text()
    assert content.count(section) == 1
    key = "gEfiMdeModulePkgTokenSpaceGuid.PcdDriverHealthConfigureForm"
    dsc.write_text(content.replace(section, section + "\n  " + key + "|{" + ", ".join(["0x00"] * 16) + "}"))


def select_menu(r, dst, quiet, menu):
    dsc = dst / "hes.dsc"
    if quiet:
        libname = "HesMenuLib" if menu else "HesQuietLib"
        menulib = dst / libname
        shutil.copytree(r / "upstream/package/UniXNUPkg/Library/UniXNULib", menulib, dirs_exist_ok=True)
        replace_once(
            dsc,
            "UniXNULib|UniXNUPkg/Library/UniXNULib/UniXNULib.inf",
            f"UniXNULib|hesPkg/{libname}/UniXNULib.inf",
        )
        if menu:
            # With no keyboard, the library otherwise highlights Restart after
            # two seconds, although the timer always boots the default entry.
            replace_once(
                menulib / "Menu.c",
                "if (!HasInput && (RotateMs == 0))",
                "if (!Countdown && !HasInput && (RotateMs == 0))",
            )
            # A failed timer must not strand a tablet without keyboard input.
            timer = "gBS->SetTimer (Timer, TimerPeriodic, EFI_TIMER_PERIOD_MILLISECONDS (TICK_MS));"
            replace_once(menulib / "Menu.c", timer, "Status = " + timer + fragment("menu-timer.inc"))
        else:
            # Skip the initial menu but retain interactive recovery on failure.
            replace_once(menulib / "Menu.c", "  Count    = Config->EntryCount;", fragment("menu-default.inc"))
    if quiet and not menu:
        entry = dst / "DarwinBoot/Entry.S"
        asm = entry.read_text()
        start = asm.index("  // Paint and flush a 24x24 green square")
        end = asm.index("  add x5, x2, x3", start)
        assert "str w12, [x11, x13]" in asm[start:end]
        entry.write_text(asm[:start] + asm[end:])
        boot = dst / "DarwinBoot/DarwinBoot.c"
        text = boot.read_text()
        sig = "DiagDraw (CONST CHAR16 *Text, UINTN Row)\n{"
        assert text.count(sig) == 1
        text = text.replace(sig, sig + "\n  return; // HES quiet diagnostic overlay")
        # Leave the firmware error path and USB capture intact.
        import re

        text = re.sub(r'(?m)^(\s*)Print \(L"DARWINBOOT:', r'\1if (FALSE) Print (L"DARWINBOOT:', text)
        boot.write_text(text)
