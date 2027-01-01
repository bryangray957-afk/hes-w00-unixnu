  {
    VOID *H = GetFirstGuidHob (&mRelease139Guid);
    UINTN N = AsciiStrLen (Args->CommandLine);
    if (H != NULL && GET_GUID_HOB_DATA_SIZE (H) == 8 &&
        AsciiStrStr (Args->CommandLine, "rel139") == NULL &&
        sizeof (Args->CommandLine) - N >= sizeof (" rel139=999999")) {
      CONST UINT32 *W = GET_GUID_HOB_DATA (H);
      if (W[0] == ~W[1] && (W[0] & ~9U) == 0x13900)
        AsciiSPrint (Args->CommandLine + N, sizeof (Args->CommandLine) - N,
                     " rel139=%u", W[0]);
    }
  }
