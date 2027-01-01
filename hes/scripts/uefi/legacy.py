"""Archived D86–98, D125/127 and D156–182 diagnostics. Never imported by daily builds."""

import os
from prepare_sec112 import replace_once


def inspect_boot(r, dst, source, marker):
    inf = source.with_suffix(".inf")
    mm = dst / "Library/MemoryMapLib/MemoryMapLib.c"
    if os.environ.get("HES_D86") == "1":
        delay = r"""
  DEBUG ((DEBUG_ERROR, "D86 UEFI WAIT 12 S\n"));
  for (UINTN Second = 0; Second < 12; ++Second) {
    gBS->Stall (1000000);
  }
  DEBUG ((DEBUG_ERROR, "D86 UEFI WAIT DONE\n"));
"""
        original = source.read_text()
        assert original.count(marker) == 1
        source.write_text(original.replace(marker, delay + marker))

    if any(os.environ.get(f"HES_D{n}") == "1" for n in (87, 88, 89, 90, 91, 92, 96, 97, 98)):
        sample = r"""
  {
    register UINT64 R0 __asm__("x0") = 0x86000006U;
    register UINT64 R1 __asm__("x1") = 0;
    register UINT64 R2 __asm__("x2") = 0;
    register UINT64 R3 __asm__("x3") = 0;
    __asm__ volatile ("smc #0" : "+r"(R0), "+r"(R1), "+r"(R2), "+r"(R3)
      :: "memory", "x4", "x5", "x6", "x7", "x8", "x9", "x10", "x11", "x12",
         "x13", "x14", "x15", "x16", "x17");
    DEBUG ((DEBUG_ERROR, "D87 FW RC %x X1 %lx X2 %lu\n", (UINT32)R0, R1, R2));
  }
"""
        if (
            os.environ.get("HES_D90") == "1"
            or os.environ.get("HES_D91") == "1"
            or os.environ.get("HES_D92") == "1"
            or os.environ.get("HES_D96") == "1"
            or os.environ.get("HES_D97") == "1"
            or os.environ.get("HES_D98") == "1"
        ):
            import subprocess

            assert os.environ.get("HES_UFS_D47") == "1"
            assert '"APSS_HM",            0x17000000, 0x02000000' in mm.read_text()
            assert '"AOSS",               0x0B000000, 0x04000000' in mm.read_text()

            def cells(node, prop):
                raw = subprocess.check_output(
                    ["fdtget", "-tx", r / "private/running.dtb", "/soc/" + node, prop]
                )
                return [int(x, 16) for x in raw.split()]

            arb = "arbiter@c400000"
            bus = arb + "/spmi@c426000"
            assert cells("qcom,wdt@17600000", "reg") == [0, 0x17600000, 0, 0x1000]
            assert cells(arb, "qcom,ee") == [0]
            assert cells(arb, "reg") == [
                0,
                0xC400000,
                0,
                0x3000,
                0,
                0xC900000,
                0,
                0x400000,
                0,
                0xC4C0000,
                0,
                0x400000,
                0,
                0xC403000,
                0,
                0x8000,
            ]
            assert cells(bus, "reg")[-4:] == [0, 0xC42A000, 0, 0x8000]
            pmic = bus + "/pmk8850@0"
            assert cells(pmic, "reg") == [0, 0]
            for n, addr in enumerate((0x7400, 0x7500)):
                node = pmic + f"/sdam@{addr:x}"
                assert cells(node, "reg") == [addr]
                assert cells(node, "phandle") == [cells("pmic-pon-log", "nvmem")[n]]
            pon = (r / "hes/scripts/hes-pon-d90.inc").read_text()
            template = (r / "hes/scripts/hes-watchdog-d90.inc").read_text()
            if (
                os.environ.get("HES_D91") == "1"
                or os.environ.get("HES_D92") == "1"
                or os.environ.get("HES_D96") == "1"
                or os.environ.get("HES_D97") == "1"
                or os.environ.get("HES_D98") == "1"
            ):
                from screen_d91 import install

                template = install(source, pon, template)
                if (
                    os.environ.get("HES_D92") == "1"
                    or os.environ.get("HES_D96") == "1"
                    or os.environ.get("HES_D97") == "1"
                    or os.environ.get("HES_D98") == "1"
                ):
                    from screen_d91 import single_layer

                    template = single_layer(source, template)
                    if (
                        os.environ.get("HES_D96") == "1"
                        or os.environ.get("HES_D97") == "1"
                        or os.environ.get("HES_D98") == "1"
                    ):
                        imem = "qcom,msm-imem@14680000"
                        assert cells(imem, "reg") == [0, 0x14680000, 0, 0x1000]
                        assert cells(imem + "/restart_reason@65c", "reg") == [0x65C, 4]
                        cell = pmic + "/sdam@7100/restart@48"
                        assert cells(pmic + "/sdam@7100", "reg") == [0x7100]
                        assert cells(cell, "reg") == [0x48, 1] and cells(cell, "bits") == [1, 7]
                        assert cells(cell, "phandle") == cells("reboot_reason", "nvmem-cells")
                        source.write_text(source.read_text().replace("D92 ", "D96 "))
                        rev = next(n for n in (98, 97, 96) if os.environ.get(f"HES_D{n}") == "1")
                        if rev >= 97:
                            source.write_text(source.read_text().replace("D96 ", f"D{rev} "))
                        template = (r / f"hes/scripts/hes-reasons-d{rev}.inc").read_text()
            else:
                anchor = "#include <Library/UefiBootServicesTableLib.h>"
                assert source.read_text().count(anchor) == 1
                source.write_text(source.read_text().replace(anchor, anchor + "\n" + pon))
            sample = template.replace(
                "/* STATUS */", sample[sample.index("    register") : sample.index("    DEBUG")]
            )
        elif os.environ.get("HES_D89") == "1":
            # APSS_HM already maps this HES page as device memory.
            assert os.environ.get("HES_UFS_D47") == "1"  # IoLib
            assert "17600000-17600fff : 17600000.qcom,wdt wdt-base" in (r / "private/iomem.txt").read_text()
            assert "wdog: qcom,wdt@17600000 {" in (r / "private/running.dts").read_text()
            assert '"APSS_HM",            0x17000000, 0x02000000' in mm.read_text()
            inf.write_text(
                inf.read_text().replace(
                    "[Protocols]", "[Protocols]\n  gEfiWatchdogTimerArchProtocolGuid ## SOMETIMES_CONSUMES"
                )
            )
            source.write_text("#include <Uefi.h>\n#include <Protocol/WatchdogTimer.h>\n" + source.read_text())
            template = (r / "hes/scripts/hes-watchdog-d89.inc").read_text()
            assert template.count("/* STATUS */") == 1
            sample = template.replace(
                "/* STATUS */", sample[sample.index("    register") : sample.index("    DEBUG")]
            )
        elif os.environ.get("HES_D88") == "1":
            sample = sample.replace("D87 FW RC", "D88 FW %u RC").replace(
                "(UINT32)R0, R1, R2", "(UINT32)Elapsed, (UINT32)R0, R1, R2"
            )
            sample = (
                r"""
  for (UINTN Elapsed = 0; Elapsed <= 55; ++Elapsed) {
    if (Elapsed != 0 && EFI_ERROR (gBS->Stall (1000000))) {
      DEBUG ((DEBUG_ERROR, "D88 STALL FAILED\n"));
      break;
    }
    if (Elapsed % 5 == 0 || Elapsed >= 35)
"""
                + sample
                + r"""
  }
  DEBUG ((DEBUG_ERROR, "D88 LEAVING PROBE\n"));
"""
            )
        original = source.read_text()
        assert original.count(marker) == 1
        source.write_text(original.replace(marker, sample + marker))

    if any(os.environ.get(f"HES_D{n}") == "1" for n in (93, 94, 95)):
        assert os.environ.get("HES_UFS_D47") == "1"
        assert "17600000-17600fff : 17600000.qcom,wdt wdt-base" in (r / "private/iomem.txt").read_text()
        anchor = "STATIC\nEFI_STATUS\nAllocateWindow ("
        c = source.read_text()
        assert c.count(anchor) == c.count(marker) == 1
        revision = next(n for n in (95, 94, 93) if os.environ.get(f"HES_D{n}") == "1")
        code = (r / f"hes/scripts/hes-watchdog-d{revision}.inc").read_text()
        source.write_text(c.replace(anchor, code + anchor).replace(marker, "  HesRun93 ();\n" + marker))


def inspect_ufs(r, source):
    if os.environ.get("HES_D125") == "1":
        assert os.environ.get("HES_D124") == "1"
        anchor = "  UINT32 Check116 = 0;"
        replace_once(source, anchor, anchor + "\n  UINT32 Diag125 = 0x5100FF00U;")
        anchor = '      DEBUG ((DEBUG_ERROR, "D115 MAP S%u'
        replace_once(source, anchor, (r / "hes/scripts/diag125.inc").read_text() + anchor)
        anchor = '  DEBUG ((DEBUG_ERROR, "D116 HOLD S'
        replace_once(
            source,
            anchor,
            """  {
    UINTN Used125 = AsciiStrLen (Args->CommandLine);
    if (AsciiStrStr (Args->CommandLine, "hesdiag125=") == NULL &&
        sizeof (Args->CommandLine) - Used125 >= sizeof (" hesdiag125=2147483647")) {
      AsciiSPrint (Args->CommandLine + Used125, sizeof (Args->CommandLine) - Used125,
                   " hesdiag125=%u", Diag125 | Check116);
    }
  }
"""
            + anchor,
        )

    if os.environ.get("HES_D127") == "1":
        assert os.environ.get("HES_D126") == "1"
        anchor = "STATIC UINT32 mEarly"
        replace_once(source, anchor, (r / "hes/scripts/free127.inc").read_text() + anchor)
        anchor = "  UINT32 Check116 = 0;"
        replace_once(source, anchor, anchor + "\n  UINT32 Info127=0, Bounds127=0;")
        anchor = '      DEBUG ((DEBUG_ERROR, "D115 MAP S%u'
        replace_once(source, anchor, (r / "hes/scripts/report127.inc").read_text() + anchor)
        anchor = "  if (Check116 == 8 && Held116 != 0) {\n    UINTN Used118"
        replace_once(
            source,
            anchor,
            """  {
    UINTN N127=AsciiStrLen(Args->CommandLine);
    if (Info127 && sizeof(Args->CommandLine)-N127 >= sizeof(" hesinfo127=2147483647 hesbound127=2147483647 hestag118=2147483647 heshold117=2048")) {
      AsciiSPrint(Args->CommandLine+N127,sizeof(Args->CommandLine)-N127,
                  " hesinfo127=%u hesbound127=%u",Info127,Bounds127);
    }
  }
"""
            + anchor,
        )


def inspect_usb(r, dst, source):
    driver = source.parent
    inf = source.with_suffix(".inf")
    sec136 = dst / "Sec112/Sec.c"
    c139 = dst / "Detach139/ArmSmmuDetachLib.c"
    if os.environ.get("HES_D156") == "1":
        assert os.environ.get("HES_D153") == "1"
        for path in (sec136, source):
            anchor = "STATIC EFI_GUID mPlan153Guid"
            replace_once(
                path,
                anchor,
                """STATIC EFI_GUID mPre156Guid = {
  0xd1564a21, 0x1eeb, 0x44be, {0x97,0x33,0xb4,0x8a,0x26,0x4c,0x17,0x50}
};
"""
                + anchor,
            )
        anchor = "  extern UINT32 gHesRelease139;"
        replace_once(
            sec136,
            anchor,
            """  UINT32 Pre156[6] = {0};
  BOOLEAN Stable156 = Usb135[0] == 0x80303 && Cb136[0] == 0x80010;
  CONST UINTN Addr156[] = {0x1500100C,0x1500180C,0x15083000,0x15083010,0x15083038,0x1508303C};
  for (UINT32 Pass = 0; Stable156 && Pass < 2; Pass++) {
    if (HesUsb135 () != 0x80303) { Stable156 = FALSE; break; }
    for (UINT32 I = 0; I < 6; I++) {
      UINT32 Value = MmioRead32 (Addr156[I]);
      if (Value == MAX_UINT32 || (Pass && Pre156[I] != Value)) { Stable156 = FALSE; break; }
      Pre156[I] = Value;
    }
  }
  Stable156 = Stable156 && HesCb136 (Usb135[0], Usb135[0], 0) == 0x80010;
"""
            + anchor,
        )
        anchor = "    BuildGuidDataHob (&mPlan153Guid, Plan153, sizeof (Plan153));"
        replace_once(
            sec136,
            anchor,
            anchor + "\n    if (Stable156) BuildGuidDataHob (&mPre156Guid, Pre156, sizeof (Pre156));",
        )
        anchor = "  for (UINTN I = 0; I < 15; ++I) gBS->Stall (1000000);"
        replace_once(
            source,
            anchor,
            """  {
    VOID *H = GetFirstGuidHob (&mPre156Guid);
    UINTN N = AsciiStrLen (Args->CommandLine);
    if (H != NULL && GET_GUID_HOB_DATA_SIZE (H) == 24 &&
        AsciiStrStr (Args->CommandLine, "pre156") == NULL &&
        sizeof (Args->CommandLine) - N >= 128) {
      CONST UINT32 *W = GET_GUID_HOB_DATA (H);
      AsciiSPrint (Args->CommandLine + N, sizeof (Args->CommandLine) - N,
                   " pre156a=0x%x pre156b=0x%x pre156c=0x%x pre156d=0x%x pre156e=0x%x pre156f=0x%x",
                   W[0],W[1],W[2],W[3],W[4],W[5]);
    }
  }
"""
            + anchor,
        )

    if os.environ.get("HES_D159") == "1":
        assert os.environ.get("HES_D156") == "1"
        for path in (sec136, source):
            anchor = "STATIC EFI_GUID mPre156Guid"
            replace_once(
                path,
                anchor,
                """STATIC EFI_GUID mProbe159Guid = {
  0xd1594a21, 0x1eeb, 0x44be, {0x97,0x33,0xb4,0x8a,0x26,0x4c,0x17,0x50}
};
"""
                + anchor,
            )
        anchor = "STATIC\nVOID\nSecMain (VOID)"
        replace_once(sec136, anchor, (r / "hes/scripts/cb159.inc").read_text() + "\n" + anchor)
        anchor = "  extern UINT32 gHesRelease139;"
        replace_once(
            sec136,
            anchor,
            """  UINT32 State159 = 0;
  if (Stable156 && Pre156[0]==0x1F000 && Pre156[1]==1 && Pre156[2]==0xE0 &&
      Pre156[3]==0x60 && !Pre156[4] && !Pre156[5]) {
    State159 = MmioRead64 (0x15083020) ? 0x100 : 0x200;
    if (MmioRead64 (0x15083028)) State159 |= 0x400;
  }
"""
            + anchor,
        )
        anchor = "  // Build CPU HOB"
        replace_once(
            sec136,
            anchor,
            """  if (State159 && Release139[0]==0x13908 && Usb135[1]==0x4FFFF && Cb136[1]==0x8FF10) {
    STATIC EFI_GUID Scratch159 = {0xd1594a22,0x1eeb,0x44be,{0x97,0x33,0xb4,0x8a,0x26,0x4c,0x17,0x50}};
    VOID *Buf159 = BuildGuidHob (&Scratch159, 8192);
    if (Buf159 != NULL) {
      ZeroMem (Buf159,8192);
      WriteBackDataCacheRange (Buf159,8192);
      State159 |= HesProbe159 (((UINT64)(UINTN)Buf159 + 4095) & ~4095ULL);
    } else State159 |= 1;
  }
  UINT32 Result159[2] = {State159,~State159};
  BuildGuidDataHob (&mProbe159Guid, Result159, sizeof (Result159));
"""
            + anchor,
        )
        anchor = "  {\n    VOID *H = GetFirstGuidHob (&mPre156Guid);"
        replace_once(
            source,
            anchor,
            """  {
    VOID *H = GetFirstGuidHob (&mProbe159Guid);
    UINTN N = AsciiStrLen (Args->CommandLine);
    if (H && GET_GUID_HOB_DATA_SIZE (H)==8 && AsciiStrStr (Args->CommandLine,"cb159")==NULL &&
        sizeof (Args->CommandLine)-N >= sizeof (" cb159=9999")) {
      CONST UINT32 *W = GET_GUID_HOB_DATA (H);
      if (W[0]==~W[1] && W[0]<2048)
        AsciiSPrint (Args->CommandLine+N,sizeof (Args->CommandLine)-N," cb159=%u",W[0]);
    }
  }
"""
            + anchor,
        )

    if os.environ.get("HES_D165") == "1":
        assert os.environ.get("HES_D159") == "1"
        anchor = "STATIC UINT32 mEntry135;"
        helpers = (
            (r / "hes/scripts/cb159.inc")
            .read_text()
            .replace(
                "// SEC only, after the platform detach, before DXE.",
                "// DarwinBoot, before the final memory map.",
            )
        )
        replace_once(
            source,
            anchor,
            anchor
            + "\n#include <Library/CacheMaintenanceLib.h>\n"
            + helpers
            + "\n"
            + (r / "hes/scripts/high165.inc").read_text(),
        )
        inf165 = driver / "DarwinBoot.inf"
        if "CacheMaintenanceLib" not in inf165.read_text():
            replace_once(inf165, "  IoLib", "  IoLib\n  CacheMaintenanceLib")
        replace_once(source, 'sizeof (" cb159=9999")', 'sizeof (" cb159=999999")')
        replace_once(source, '" cb159=%u",W[0]);', '" cb159=%u",W[0] | (HesHigh165 (W[0]) << 12));')

    if os.environ.get("HES_D166") == "1":
        assert os.environ.get("HES_D165") == "1"
        replace_once(
            source, (r / "hes/scripts/high165.inc").read_text(), (r / "hes/scripts/high166.inc").read_text()
        )
        anchor = "  Layout->Used = ALIGN_VALUE (Layout->Policy + PolicySize, SIZE_16KB) - Address;"
        replace_once(
            source,
            anchor,
            anchor
            + """
  if (Layout->Used > MAX_UINT64 - SIZE_16KB) {
    Layout->Used = MAX_UINT64;
  } else {
    Layout->Used += SIZE_16KB;
  }""",
        )
        replace_once(source, "HesHigh165 (W[0])", "HesHigh166 (W[0], Address, Allocated, Layout.Used)")

    if os.environ.get("HES_D167") == "1":
        assert os.environ.get("HES_D166") == "1"
        replace_once(
            source, (r / "hes/scripts/high166.inc").read_text(), (r / "hes/scripts/high167.inc").read_text()
        )
        replace_once(source, "Layout->Used += SIZE_16KB;", "Layout->Used += SIZE_32KB;")
        replace_once(source, "Layout->Used > MAX_UINT64 - SIZE_16KB", "Layout->Used > MAX_UINT64 - SIZE_32KB")
        replace_once(source, "HesHigh166 (W[0]", "HesHigh167 (W[0]")

    if os.environ.get("HES_D168") == "1":
        assert os.environ.get("HES_D167") == "1"
        baseline = (r / "hes/scripts/cb159.inc").read_text()
        guard = baseline.split("STATIC UINT32 HesProbe159")[0].replace("HesIdle159", "HesDetached168")
        guard = guard.replace("MmioRead32 (C+0x10)==0x60 && MmioRead32 (C+0x30)==0 &&", "").replace(
            "MmioRead32 (C+0x38)==0 && ", ""
        )
        assert all(x not in guard for x in ("C+0x10", "C+0x30", "C+0x38"))
        original = (r / "hes/scripts/high167.inc").read_text()
        high = original.replace("HesProbe159 (Page)", "HesContext168 (Page)").replace(
            "return 0x98;", "return 0xA8;"
        )
        replace_once(source, original, guard + (r / "hes/scripts/context168.inc").read_text() + high)
        # The SEC copy still performs the D159 low-page trial.
        replace_once(source, baseline[baseline.index("STATIC UINT32 HesProbe159") :], "")

    if os.environ.get("HES_D169") == "1":
        assert os.environ.get("HES_D168") == "1"
        original = (r / "hes/scripts/context168.inc").read_text()
        replace_once(source, original, (r / "hes/scripts/context169.inc").read_text())
        replace_once(source, 'sizeof (" cb159=999999")', 'sizeof (" cb159=999999 t169=0xFFFFFFFF")')
        anchor = """      if (W[0]==~W[1] && W[0]<2048)
        AsciiSPrint (Args->CommandLine+N,sizeof (Args->CommandLine)-N," cb159=%u",W[0] | (HesHigh167 (W[0], Address, Allocated, Layout.Used) << 12));"""
        replace_once(
            source,
            anchor,
            """      if (W[0]==~W[1] && W[0]<2048) {
        UINT32 R169 = HesHigh167 (W[0], Address, Allocated, Layout.Used);
        AsciiSPrint (Args->CommandLine+N,sizeof (Args->CommandLine)-N," cb159=%u t169=0x%x",W[0] | (R169 << 12),mRead169);
      }""",
        )

    if os.environ.get("HES_D170") == "1":
        assert os.environ.get("HES_D169") == "1"
        original = (r / "hes/scripts/context169.inc").read_text()
        ctx = original.replace(
            "// Disabled CB3 only. Never write SCTLR, CBAR, ASID or stream routing.",
            "// Detached CB3, SCTLR.M readback only. No stream attachment.",
        )
        anchor = "  while (Done) {"
        assert ctx.count(anchor) == 1
        replace_once(
            source, original, ctx.replace(anchor, (r / "hes/scripts/enable170.inc").read_text() + anchor)
        )
        replace_once(source, "  return 0xA8;", "  return 0xB8;")

    if os.environ.get("HES_D171") == "1":
        assert os.environ.get("HES_D170") == "1"
        if "TimerLib" not in inf.read_text():
            replace_once(inf, "  IoLib", "  IoLib\n  TimerLib")
        replace_once(
            source, "#include <Library/IoLib.h>", "#include <Library/IoLib.h>\n#include <Library/TimerLib.h>"
        )
        anchor = "STATIC UINT32 HesContext168 (UINT64 Page)"
        replace_once(source, anchor, (r / "hes/scripts/sync171.inc").read_text() + "\n" + anchor)
        anchor = "  // No stream is attached. Leave all other SCTLR bits unchanged."
        replace_once(
            source,
            anchor,
            """  if (Result==0x88) {
    if (!HesGuard169 (Seen)) return 4;
    UINT32 Before=HesSync171 ();
    if (Before) Result=0x40+Before;
  }
"""
            + anchor,
        )
        anchor = "    if (First!=0xE1 || Second!=0xE1) Result=0x30;"
        replace_once(
            source,
            anchor,
            anchor
            + """
    UINT32 After=HesSync171 ();
    if (After) Result=0x50+After;""",
        )
        replace_once(source, "  return 0xB8;", "  return 0xC8;")

    if os.environ.get("HES_D172") == "1":
        assert os.environ.get("HES_D171") == "1"
        replace_once(
            source,
            "  for (UINTN I = 0; I < 15; ++I) gBS->Stall (1000000);",
            "  // D172 end of firmware diagnostics",
        )

    if os.environ.get("HES_D181") == "1":
        assert os.environ.get("HES_D172") == "1"
        replace_once(c139, "UINT32 gHesRelease139;", "UINT32 gHesRelease139;\nUINT32 gFreed181[3];")
        anchor = "    ArmSmmuFreeContextBank (i);"
        replace_once(c139, anchor, anchor + "\n    if (i<81) gFreed181[i/32] |= 1U << (i%32);")
        for path in (sec136, source):
            anchor = "STATIC EFI_GUID mProbe159Guid"
            replace_once(
                path,
                anchor,
                """STATIC EFI_GUID mRetained181Guid = {
  0xd1814a21, 0x1eeb, 0x44be, {0x97,0x33,0xb4,0x8a,0x26,0x4c,0x17,0x50}
};
"""
                + anchor,
            )
        anchor = "STATIC\nVOID\nSecMain (VOID)"
        replace_once(sec136, anchor, (r / "hes/scripts/retained181.inc").read_text() + "\n" + anchor)
        anchor = "  gHesRelease139 = 0;"
        replace_once(
            sec136,
            anchor,
            anchor
            + """
  extern UINT32 gFreed181[3];
  ZeroMem (gFreed181, 3*sizeof(UINT32));""",
        )
        anchor = "  // Build CPU HOB"
        replace_once(
            sec136,
            anchor,
            """  if (Release139[0]==0x13908 && Usb135[1]==0x4FFFF && Cb136[1]==0x8FF10) {
    UINT32 V181 = HesRetained181 (gFreed181);
    UINT32 R181[2] = {0x1810000U | V181, ~(0x1810000U | V181)};
    BuildGuidDataHob (&mRetained181Guid,R181,sizeof (R181));
  }
"""
            + anchor,
        )
        anchor = "  // D172 end of firmware diagnostics"
        replace_once(
            source,
            anchor,
            anchor
            + """
  {
    VOID *H = GetFirstGuidHob (&mRetained181Guid);
    UINTN N = AsciiStrLen (Args->CommandLine);
    if (H && GET_GUID_HOB_DATA_SIZE (H)==8 && AsciiStrStr (Args->CommandLine,"ret181")==NULL &&
        sizeof (Args->CommandLine)-N >= sizeof (" ret181=0xFFFFFFFF")) {
      CONST UINT32 *W = GET_GUID_HOB_DATA (H);
      if (W[0]==~W[1] && (W[0]&0xFFFFF800U)==0x1810000U)
        AsciiSPrint (Args->CommandLine+N,sizeof (Args->CommandLine)-N," ret181=0x%x",W[0]);
    }
  }""",
        )

    if os.environ.get("HES_D182") == "1":
        assert os.environ.get("HES_D172") == "1"
        replace_once(c139, "UINT32 gHesRelease139;", "UINT32 gHesRelease139;\nUINT32 gFreed182[3];")
        anchor = "    ArmSmmuFreeContextBank (i);"
        replace_once(c139, anchor, anchor + "\n    if (i<81) gFreed182[i/32] |= 1U << (i%32);")
        for path in (sec136, source):
            anchor = "STATIC EFI_GUID mProbe159Guid"
            replace_once(
                path,
                anchor,
                """STATIC EFI_GUID mRetained182Guid = {
  0xd1824a21, 0x1eeb, 0x44be, {0x97,0x33,0xb4,0x8a,0x26,0x4c,0x17,0x50}
};
"""
                + anchor,
            )
        anchor = "STATIC\nVOID\nSecMain (VOID)"
        replace_once(sec136, anchor, (r / "hes/scripts/retained182.inc").read_text() + "\n" + anchor)
        anchor = "  gHesRelease139 = 0;"
        replace_once(
            sec136,
            anchor,
            anchor
            + """
  extern UINT32 gFreed182[3];
  ZeroMem (gFreed182, 3*sizeof(UINT32));""",
        )
        anchor = "  // Build CPU HOB"
        replace_once(
            sec136,
            anchor,
            """  if (Release139[0]==0x13908 && Usb135[1]==0x4FFFF && Cb136[1]==0x8FF10) {
    UINT32 V182 = HesRetained182 (gFreed182);
    UINT32 R182[2] = {0x52000000U | V182, ~(0x52000000U | V182)};
    BuildGuidDataHob (&mRetained182Guid,R182,sizeof (R182));
  }
"""
            + anchor,
        )
        anchor = "  // D172 end of firmware diagnostics"
        replace_once(
            source,
            anchor,
            anchor
            + """
  {
    VOID *H = GetFirstGuidHob (&mRetained182Guid);
    UINTN N = AsciiStrLen (Args->CommandLine);
    if (H && GET_GUID_HOB_DATA_SIZE (H)==8 && AsciiStrStr (Args->CommandLine,"ret182")==NULL &&
        sizeof (Args->CommandLine)-N >= sizeof (" ret182=0xFFFFFFFF")) {
      CONST UINT32 *W = GET_GUID_HOB_DATA (H);
      if (W[0]==~W[1] && (W[0]&0xFE000000U)==0x52000000U)
        AsciiSPrint (Args->CommandLine+N,sizeof (Args->CommandLine)-N," ret182=0x%x",W[0]);
    }
  }""",
        )
