  if (Check116 == 8 && Held116 != 0) {
    UINTN Used = AsciiStrLen (Args->CommandLine);
    if (AsciiStrStr (Args->CommandLine, "heshold117=") != NULL ||
        sizeof (Args->CommandLine) - Used < sizeof (" heshold117=2048")) {
      Status = EFI_BAD_BUFFER_SIZE;
      goto Fail;
    }
    AsciiSPrint (Args->CommandLine + Used, sizeof (Args->CommandLine) - Used,
                 " heshold117=%u", (UINT32)(1 + ((Held116 - 0xB8000000ULL) >> 16)));
  }
