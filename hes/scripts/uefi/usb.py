"""Hand off UFS and USB ownership through the SEC and DarwinBoot records."""

import os
from . import fragment
from prepare_sec112 import replace_once


def handoff(r, u, dst, source):
    if os.environ.get("HES_D135") == "1":
        assert os.environ.get("HES_D126") == "1" and os.environ["HES_REV"] == "113"
        from prepare_usb135 import install_usb135

        install_usb135(r, dst, source)

    if os.environ.get("HES_D136") == "1":
        assert os.environ.get("HES_D135") == "1"
        sec136 = dst / "Sec112/Sec.c"
        for path in (sec136, source):
            anchor = "STATIC EFI_GUID mUsb135Guid"
            replace_once(
                path,
                anchor,
                """STATIC EFI_GUID mCb136Guid = {
  0xd1364a21, 0x1eeb, 0x44be, {0x97,0x33,0xb4,0x8a,0x26,0x4c,0x17,0x50}
};
"""
                + anchor,
            )
        anchor = "STATIC VOID\nHesSecCapture"
        replace_once(sec136, anchor, (r / "hes/scripts/cb136.inc").read_text() + anchor)
        replace_once(
            sec136,
            "  PlatformInitialize ();",
            """  UINT32 Cb136[2];
  Cb136[0] = HesCb136 (Usb135[0], Usb135[0], 0);
  PlatformInitialize ();""",
        )
        anchor = "  Usb135[1] = HesUsb135 ();"
        replace_once(sec136, anchor, anchor + "\n  Cb136[1] = HesCb136 (Usb135[1], Usb135[0], 1);")
        anchor = "  BuildGuidDataHob (&mUsb135Guid, Usb135, sizeof (Usb135));"
        replace_once(sec136, anchor, anchor + "\n  BuildGuidDataHob (&mCb136Guid, Cb136, sizeof (Cb136));")
        anchor = '  DEBUG ((DEBUG_ERROR, "D110 CTRL '
        replace_once(source, anchor, fragment("cb-args.inc") + anchor)

    passive_release = os.environ.get("HES_PASSIVE_RELEASE") == "1"
    joint = os.getenv("HES_JOINT_USB") == "1"
    if joint:
        assert passive_release and all(
            os.getenv("HES_" + k) == "1" for k in ("EXIT_RECORD", "RAM_RETURN", "D136", "D139", "D153")
        )
        passive_release = False  # use the CB136 HOB anchor for the same detach library
    if passive_release or os.environ.get("HES_D139") == "1":
        if passive_release:
            assert os.environ.get("HES_EXIT_RECORD") == "1" and os.environ.get("HES_D136") != "1"
            assert os.environ.get("HES_RAM_RETURN") == "1" and os.environ["HES_REV"] == "113"
            sec136 = dst / "Sec112/Sec.c"
        else:
            assert os.environ.get("HES_D136") == "1"
        import shutil

        lib139 = dst / "Detach139"
        shutil.copytree(u / "Silicon/Qualcomm/QcomPkg/Library/ArmSmmuDetachLib", lib139, dirs_exist_ok=True)
        replace_once(
            dst / "D112QcomPkg.dsc.inc",
            "QcomPkg/Library/ArmSmmuDetachLib/ArmSmmuDetachLib.inf",
            "hesPkg/Detach139/ArmSmmuDetachLib.inf",
        )
        c139 = lib139 / "ArmSmmuDetachLib.c"
        replace_once(c139, "VOID\nArmSmmuDetachAll (", "UINT32 gHesRelease139;\nVOID\nArmSmmuDetachAll (")
        replace_once(c139, "  UINT32 ContextBank[16];", "  gHesRelease139 = 0;\n  UINT32 ContextBank[16];")
        replace_once(
            c139,
            "    ArmSmmuFreeContextBank (i);",
            """    ArmSmmuFreeContextBank (i);
    if (i == 0 || i == 3) gHesRelease139 |= 1U << i;""",
        )
        replace_once(
            c139,
            "  ArmSmmuDetachAll (SkipStreams, SkipStreamCount);",
            """  ArmSmmuDetachAll (SkipStreams, SkipStreamCount);
  if (SmmuDevice.BaseAddress == 0x15000000 && Id1 == 0x60000051)
    gHesRelease139 |= 0x13900;""",
        )
        for path in (sec136, source):
            anchor = "STATIC EFI_GUID mCb136Guid" if not passive_release else '#include "HesSec112.h"'
            replace_once(
                path,
                anchor,
                """STATIC EFI_GUID mRelease139Guid = {
  0xd1394a21, 0x1eeb, 0x44be, {0x97,0x33,0xb4,0x8a,0x26,0x4c,0x17,0x50}
};
"""
                + anchor,
            )
        anchor = "  PlatformInitialize ();"
        replace_once(sec136, anchor, fragment("detach.inc"))
        anchor = "  BuildGuidDataHob (&mCb136Guid, Cb136, sizeof (Cb136));"
        if passive_release:
            anchor = "  BuildGuidDataHob (&mHesSecGuid, &Samples, sizeof (Samples));"
        replace_once(
            sec136,
            anchor,
            anchor + "\n  BuildGuidDataHob (&mRelease139Guid, Release139, sizeof (Release139));",
        )
        anchor = '  DEBUG ((DEBUG_ERROR, "D110 SMR '
        replace_once(source, anchor, fragment("release-args.inc") + anchor)

    if os.environ.get("HES_D153") == "1":
        assert os.environ.get("HES_D139") == "1"
        for path in (sec136, source):
            anchor = "STATIC EFI_GUID mRelease139Guid"
            replace_once(
                path,
                anchor,
                """STATIC EFI_GUID mPlan153Guid = {
  0xd1534a21, 0x1eeb, 0x44be, {0x97,0x33,0xb4,0x8a,0x26,0x4c,0x17,0x50}
};
"""
                + anchor,
            )
        anchor = "  BuildGuidDataHob (&mRelease139Guid, Release139, sizeof (Release139));"
        replace_once(sec136, anchor, anchor + fragment("usb-plan.inc"))
        anchor = '  DEBUG ((DEBUG_ERROR, "D110 SMR %08x S2CR %08x\\n", Smr, Route));'
        replace_once(source, anchor, anchor + fragment("usb-plan-args.inc"))
    return joint


def retain(r, dst, source, joint):
    sec136 = dst / "Sec112/Sec.c"
    c139 = dst / "Detach139/ArmSmmuDetachLib.c"
    if joint or os.environ.get("HES_D183") == "1":
        assert joint or os.environ.get("HES_D172") == "1"
        replace_once(c139, "UINT32 gHesRelease139;", "UINT32 gHesRelease139;\nUINT32 gFreed183[3];")
        anchor = "    ArmSmmuFreeContextBank (i);"
        replace_once(c139, anchor, anchor + "\n    if (i<81) gFreed183[i/32] |= 1U << (i%32);")
        for path in (sec136, source):
            anchor = "STATIC EFI_GUID mPlan153Guid" if joint else "STATIC EFI_GUID mProbe159Guid"
            replace_once(
                path,
                anchor,
                """STATIC EFI_GUID mRetained183Guid = {
  0xd1834a21, 0x1eeb, 0x44be, {0x97,0x33,0xb4,0x8a,0x26,0x4c,0x17,0x50}
};
"""
                + anchor,
            )
        anchor = "STATIC\nVOID\nSecMain (VOID)"
        replace_once(sec136, anchor, (r / "hes/scripts/retained183.inc").read_text() + "\n" + anchor)
        anchor = "  gHesRelease139 = 0;"
        replace_once(
            sec136,
            anchor,
            anchor
            + """
  extern UINT32 gFreed183[3];
  ZeroMem (gFreed183, 3*sizeof(UINT32));""",
        )
        anchor = "  // Build CPU HOB"
        replace_once(sec136, anchor, fragment("retained.inc") + anchor)
        anchor = (
            '  DEBUG ((DEBUG_ERROR, "D110 SMR %08x S2CR %08x\\n", Smr, Route));'
            if joint
            else "  // D172 end of firmware diagnostics"
        )
        replace_once(source, anchor, anchor + fragment("retained-args.inc"))
