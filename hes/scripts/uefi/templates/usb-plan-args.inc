
  {
    VOID *H = GetFirstGuidHob (&mPlan153Guid);
    UINTN N = AsciiStrLen (Args->CommandLine);
    if (H != NULL && GET_GUID_HOB_DATA_SIZE (H) == 16 &&
        AsciiStrStr (Args->CommandLine, "plan153") == NULL &&
        sizeof (Args->CommandLine) - N >= sizeof (" plan153=832")) {
      CONST UINT32 *W = GET_GUID_HOB_DATA (H);
      if (W[0] == 0x15000000 && W[1] == 0x40 && W[2] == 3 && W[3] == 0x13908 &&
          mEntry135 == 0x4FFFF && HesUsb135 () == 0x4FFFF)
        AsciiSPrint (Args->CommandLine + N, sizeof (Args->CommandLine) - N,
                     " plan153=%u", (W[2] << 8) | W[1]);
    }
  }