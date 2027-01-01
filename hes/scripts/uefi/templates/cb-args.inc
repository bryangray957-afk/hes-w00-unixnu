  {
    VOID *H = GetFirstGuidHob (&mCb136Guid);
    UINTN N = AsciiStrLen (Args->CommandLine);
    if (H != NULL && GET_GUID_HOB_DATA_SIZE (H) == 8 &&
        AsciiStrStr (Args->CommandLine, "cb136") == NULL &&
        sizeof (Args->CommandLine) - N >= sizeof (" cb136a=999999 cb136b=999999")) {
      CONST UINT32 *W = GET_GUID_HOB_DATA (H);
      if (W[0] <= 0x8FFFF && W[1] <= 0x8FFFF)
        AsciiSPrint (Args->CommandLine + N, sizeof (Args->CommandLine) - N,
                     " cb136a=%u cb136b=%u", W[0], W[1]);
    }
  }
