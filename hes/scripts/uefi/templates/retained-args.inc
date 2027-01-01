
  {
    VOID *H = GetFirstGuidHob (&mRetained183Guid);
    UINTN N = AsciiStrLen (Args->CommandLine);
    if (H && GET_GUID_HOB_DATA_SIZE (H)==16 && AsciiStrStr (Args->CommandLine,"ret183")==NULL && AsciiStrStr (Args->CommandLine,"mod183")==NULL &&
        sizeof (Args->CommandLine)-N >= sizeof (" ret183=0xFFFFFFFF mod183=0xFFFFFFFF")) {
      CONST UINT32 *W = GET_GUID_HOB_DATA (H);
      if (W[0]==~W[1] && W[2]==~W[3] && (W[2]>>24)==0x54 && (W[0]&0xFE000000U)==0x52000000U)
        AsciiSPrint (Args->CommandLine+N,sizeof (Args->CommandLine)-N," ret183=0x%x mod183=0x%x",W[0],W[2]);
    }
  }